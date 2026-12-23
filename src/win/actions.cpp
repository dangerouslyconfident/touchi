#include "win/actions.hpp"

#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>

#include "core/scroll_coaster.hpp"
#include "win/app_messages.hpp"
#include "win/brightness.hpp"
#include "win/foreground.hpp"
#include "win/keys.hpp"
#include "win/theme.hpp"
#include "win/volume.hpp"

namespace touchi {
namespace {

// A prepared control is used if the swipe starts within this long.
constexpr ULONGLONG kPreparedForMs = 2000;
// The app switcher lets go of Alt if no command comes for this long, in case
// the end of a gesture was ever lost: a stuck Alt key would be miserable.
constexpr auto kSwitcherTimeout = std::chrono::seconds(4);
// A gliding scroll moves this often: about a frame on a 120 Hz screen.
constexpr auto kGlideTick = std::chrono::milliseconds(8);

double nowMs() {
  static const double msPerTick = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 1000.0 / static_cast<double>(f.QuadPart);
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return static_cast<double>(t.QuadPart) * msPerTick;
}

KeyCombo key(UINT vk, bool ctrl = false, bool shift = false, bool win = false) {
  KeyCombo k;
  k.vk = vk;
  k.ctrl = ctrl;
  k.shift = shift;
  k.win = win;
  return k;
}

// The program in front, as exeKey() writes it: whose volume App volume changes.
std::string foregroundExe() { return exeKey(narrow(windowProgramPath(GetForegroundWindow()))); }

// Volume, an app's volume and brightness, from the first touch to the end of
// the swipe.
class Levels {
 public:
  explicit Levels(std::function<void(const OsdInfo&)> report) : report_(std::move(report)) {}

  void prepare(Action action, POINT cursor) {
    if (gesture_ != 0) return;  // one is running: leave it be
    close();
    prepared_ = {};
    prepared_.action = action;
    prepared_.monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    prepared_.at = GetTickCount64();
    if (action == Action::AppVolume) prepared_.exe = foregroundExe();
    prepared_.ok = open(action, cursor, prepared_.exe, prepared_.level, prepared_.muted);
  }

  void begin(const ActionCommand& c, POINT cursor) {
    const std::string exe = c.action == Action::AppVolume ? foregroundExe() : std::string();
    const bool usePrepared =
        prepared_.ok && prepared_.action == c.action &&
        GetTickCount64() - prepared_.at < kPreparedForMs && prepared_.exe == exe &&
        (c.action != Action::Brightness ||
         prepared_.monitor == MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST));
    gesture_ = c.gesture;
    action_ = c.action;
    edge_ = c.edge;
    muted_ = false;
    if (usePrepared) {
      ok_ = true;
      base_ = prepared_.level;
      muted_ = prepared_.muted;
      // Reading a volume again costs next to nothing and catches a change
      // made with the keyboard in the meantime. Brightness takes too long.
      if (action_ == Action::Volume) ok_ = volume_.read(base_, muted_);
      if (action_ == Action::AppVolume) ok_ = appVolume_.read(base_, muted_);
    } else {
      close();
      ok_ = open(action_, cursor, exe, base_, muted_);
    }
    prepared_ = {};
    wasMuted_ = muted_;
    OsdInfo info;
    info.action = action_;
    info.edge = edge_;
    info.available = ok_;
    info.level = base_;
    info.muted = muted_;
    report_(info);
  }

  void update(const ActionCommand& c) {
    if (c.gesture != gesture_ || !ok_) return;
    const double target = std::clamp(base_ + c.change, 0.0, 1.0);
    if (action_ == Action::Brightness) {
      brightness_.set(target);
    } else {
      const bool unmute = muted_ && target > base_;
      setVolume(target, unmute);
      if (unmute) muted_ = false;
    }
    OsdInfo info;
    info.action = action_;
    info.edge = edge_;
    info.level = target;
    info.muted = muted_;
    report_(info);
  }

  void end(const ActionCommand& c) {
    if (c.gesture != gesture_) return;
    close();
    gesture_ = 0;
  }

  // A palm: put the level, and the mute switch, back as they were.
  void cancel(const ActionCommand& c) {
    if (c.gesture != gesture_) return;
    if (ok_) {
      if (action_ == Action::Brightness) {
        brightness_.set(base_);
      } else {
        setVolume(base_, false);
        if (wasMuted_ && !muted_) {
          if (action_ == Action::Volume) volume_.setMute(true);
          else appVolume_.setMute(true);
        }
      }
    }
    OsdInfo info;
    info.action = action_;
    info.edge = edge_;
    info.cancelled = true;
    report_(info);
    close();
    gesture_ = 0;
  }

 private:
  bool open(Action action, POINT cursor, const std::string& exe, double& level, bool& muted) {
    switch (action) {
      case Action::Volume: return volume_.open(level, muted);
      case Action::AppVolume: return appVolume_.open(exe, level, muted);
      case Action::Brightness: return brightness_.open(cursor, level);
      default: return false;
    }
  }

  void setVolume(double level, bool unmute) {
    if (action_ == Action::AppVolume) appVolume_.set(level, unmute);
    else volume_.set(level, unmute);
  }

  void close() {
    volume_.close();
    appVolume_.close();
    brightness_.close();
  }

  std::function<void(const OsdInfo&)> report_;
  VolumeControl volume_;
  AppVolume appVolume_;
  BrightnessControl brightness_;
  struct {
    Action action = Action::None;
    HMONITOR monitor = nullptr;
    std::string exe;  // App volume: whose
    ULONGLONG at = 0;
    bool ok = false;
    double level = 0;
    bool muted = false;
  } prepared_;
  uint64_t gesture_ = 0;
  Action action_ = Action::None;
  Edge edge_ = Edge::Bottom;
  bool ok_ = false;
  double base_ = 0;
  bool muted_ = false;     // now
  bool wasMuted_ = false;  // when the gesture started
};

// The app switcher: Alt goes down with the first step and stays down while
// the finger slides, each step moving the selection, and lifting the finger
// switches. A palm cancels with Esc.
class Switcher {
 public:
  ~Switcher() { release(false); }
  bool holding() const { return holding_; }

  void step(int steps) {
    if (!holding_) {
      sendKey(VK_MENU, false);
      holding_ = true;
    }
    sendKeyCombo(key(VK_TAB, false, steps < 0), std::abs(steps));
  }

  void release(bool cancel) {
    if (!holding_) return;
    if (cancel) sendKeyCombo(key(VK_ESCAPE));
    sendKey(VK_MENU, true);
    holding_ = false;
  }

 private:
  bool holding_ = false;
};

// Sliding finger to wheel: keeps the fractions so slow scrolls add up, and
// lets a quick flick glide on after the finger lifts.
class Scroller {
 public:
  void scroll(const ActionCommand& c) {
    if (c.gesture != gesture_) {
      gesture_ = c.gesture;
      remainder_ = 0;
      horizontal_ = !runsVertically(c.edge);
      coaster_.stop();
    }
    coaster_.add(c.change, nowMs());
    send(c.change);
  }

  void finish(const ActionCommand& c) {
    if (c.gesture != gesture_) return;
    if (c.cancelled) coaster_.stop();  // a palm: certainly no glide
    else coaster_.release(nowMs());
  }

  bool gliding() const { return coaster_.gliding(); }
  void glide() { send(coaster_.tick(nowMs())); }
  void stop() { coaster_.stop(); }

 private:
  void send(double notches) {
    // Content follows the finger, as with two-finger scrolling on a
    // precision touchpad: sliding up moves the page up, which is the
    // wheel turning down. Reverse direction flips it.
    remainder_ -= notches * WHEEL_DELTA;
    const int delta = static_cast<int>(remainder_);  // toward zero: the rest waits
    if (delta == 0) return;
    remainder_ -= delta;
    sendWheel(delta, horizontal_);
  }

  uint64_t gesture_ = 0;
  double remainder_ = 0;
  bool horizontal_ = false;
  ScrollCoaster coaster_;
};

void performStep(const ActionCommand& c, const std::string& keyForward,
                 const std::string& keyBackward) {
  const bool forward = c.steps > 0;
  const int count = std::abs(c.steps);
  switch (c.action) {
    case Action::Seek:
      // Left / Right arrows seek in YouTube, Netflix, VLC, mpv, Media Player and most others.
      sendKeyCombo(key(forward ? VK_RIGHT : VK_LEFT), count);
      break;
    case Action::Tracks:
      sendKeyCombo(key(forward ? VK_MEDIA_NEXT_TRACK : VK_MEDIA_PREV_TRACK), count);
      break;
    case Action::Zoom:
      sendCtrlWheel(c.steps);
      break;
    case Action::Tabs:
      sendKeyCombo(key(VK_TAB, true, !forward), count);
      break;
    case Action::Desktops:
      sendKeyCombo(key(forward ? VK_RIGHT : VK_LEFT, true, false, true), count);
      break;
    case Action::Keys: {
      KeyCombo combo;
      if (parseKeyCombo(forward ? keyForward : keyBackward, combo)) sendKeyCombo(combo, count);
      break;
    }
    case Action::None:
    case Action::Volume:
    case Action::Brightness:
    case Action::Scroll:
    case Action::Apps:
    case Action::AppVolume:
      break;
  }
}

// Desktops and the app switcher have Windows' own animations; scrolling shows
// in the window itself. A popup on top would only get in the way.
bool hasPopup(Action a) {
  return a != Action::Scroll && a != Action::Desktops && a != Action::Apps;
}

}  // namespace

ActionWorker::ActionWorker(HWND ui) : ui_(ui) {}

ActionWorker::~ActionWorker() { stop(); }

void ActionWorker::start() {
  if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
}

void ActionWorker::stop() {
  if (!thread_.joinable()) return;
  push(Job{});  // Quit
  thread_.join();
}

void ActionWorker::perform(const ActionCommand& command, const EdgeSettings& edge, POINT cursor) {
  Job job;
  job.kind = Job::Kind::Command;
  job.command = command;
  job.cursor = cursor;
  if (command.kind == ActionCommand::Kind::Step && command.action == Action::Keys) {
    job.keyForward = edge.keyForward;
    job.keyBackward = edge.keyBackward;
  }
  push(std::move(job));
}

void ActionWorker::touched() {
  Job job;
  job.kind = Job::Kind::Touch;
  push(std::move(job));
}

void ActionWorker::prepare(Action action, POINT cursor) {
  Job job;
  job.kind = Job::Kind::Prepare;
  job.command.action = action;
  job.cursor = cursor;
  push(std::move(job));
}

void ActionWorker::report(const OsdInfo& info) {
  std::lock_guard lock(osdMutex_);
  osd_ = info;
  if (osdPosted_) return;  // the UI hasn't taken the last one yet: it'll get this instead
  osdPosted_ = PostMessageW(ui_, WM_TOUCHI_OSD, 0, 0) != FALSE;
}

bool ActionWorker::takeOsd(OsdInfo& out) {
  std::lock_guard lock(osdMutex_);
  if (!osdPosted_) return false;
  out = osd_;
  osdPosted_ = false;
  return true;
}

void ActionWorker::push(Job job) {
  {
    std::lock_guard lock(mutex_);
    // Level updates carry the total change, so a newer one makes a queued one
    // pointless. Scroll amounts add up.
    Job* last = queue_.empty() ? nullptr : &queue_.back();
    const bool sameGesture = last && last->kind == Job::Kind::Command &&
                             job.kind == Job::Kind::Command &&
                             last->command.gesture == job.command.gesture &&
                             last->command.kind == job.command.kind;
    if (sameGesture && job.command.kind == ActionCommand::Kind::Level) {
      *last = std::move(job);
    } else if (sameGesture && job.command.kind == ActionCommand::Kind::Scroll) {
      last->command.change += job.command.change;
    } else {
      queue_.push_back(std::move(job));
    }
  }
  cv_.notify_one();
}

void ActionWorker::run() {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    Levels levels([this](const OsdInfo& info) { report(info); });
    Switcher switcher;
    Scroller scroller;

    for (;;) {
      Job job;
      {
        std::unique_lock lock(mutex_);
        const auto ready = [this] { return !queue_.empty(); };
        if (scroller.gliding()) {
          if (!cv_.wait_for(lock, kGlideTick, ready)) {
            lock.unlock();
            scroller.glide();
            continue;
          }
        } else if (switcher.holding()) {
          if (!cv_.wait_for(lock, kSwitcherTimeout, ready)) {
            lock.unlock();
            switcher.release(false);
            continue;
          }
        } else {
          cv_.wait(lock, ready);
        }
        job = std::move(queue_.front());
        queue_.pop_front();
      }
      if (job.kind == Job::Kind::Quit) break;
      if (job.kind == Job::Kind::Touch) {
        scroller.stop();  // a finger on the pad catches a gliding page
        continue;
      }
      if (job.kind == Job::Kind::Prepare) {
        levels.prepare(job.command.action, job.cursor);
        continue;
      }

      const ActionCommand& c = job.command;
      switch (c.kind) {
        case ActionCommand::Kind::BeginLevel: levels.begin(c, job.cursor); break;
        case ActionCommand::Kind::Level: levels.update(c); break;
        case ActionCommand::Kind::EndLevel: levels.end(c); break;
        case ActionCommand::Kind::CancelLevel: levels.cancel(c); break;
        case ActionCommand::Kind::Scroll: scroller.scroll(c); break;
        case ActionCommand::Kind::Step: {
          if (c.action == Action::Apps) switcher.step(c.steps);
          else performStep(c, job.keyForward, job.keyBackward);
          if (hasPopup(c.action)) {
            OsdInfo info;
            info.action = c.action;
            info.edge = c.edge;
            info.steps = c.net;
            report(info);
          }
          break;
        }
        case ActionCommand::Kind::Finish:
          if (c.action == Action::Apps) switcher.release(c.cancelled);
          if (c.action == Action::Scroll) scroller.finish(c);
          break;
      }
    }
    switcher.release(false);
  }
  CoUninitialize();
}

}  // namespace touchi
