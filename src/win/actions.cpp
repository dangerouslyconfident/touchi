#include "win/actions.hpp"

#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "win/app_messages.hpp"
#include "win/brightness.hpp"
#include "win/keys.hpp"
#include "win/volume.hpp"

namespace touchi {
namespace {

KeyCombo key(UINT vk, bool ctrl = false, bool shift = false) {
  KeyCombo k;
  k.vk = vk;
  k.ctrl = ctrl;
  k.shift = shift;
  return k;
}

void performStep(Action action, int steps, const std::string& keyForward,
                 const std::string& keyBackward) {
  const bool forward = steps > 0;
  const int count = std::abs(steps);
  switch (action) {
    case Action::Seek:
      // Left / Right arrows seek in YouTube, Netflix, VLC, mpv, Media Player and most others.
      sendKeyCombo(key(forward ? VK_RIGHT : VK_LEFT), count);
      break;
    case Action::Tracks:
      sendKeyCombo(key(forward ? VK_MEDIA_NEXT_TRACK : VK_MEDIA_PREV_TRACK), count);
      break;
    case Action::Zoom:
      sendCtrlWheel(steps);
      break;
    case Action::Tabs:
      sendKeyCombo(key(VK_TAB, true, !forward), count);
      break;
    case Action::Keys: {
      KeyCombo combo;
      if (parseKeyCombo(forward ? keyForward : keyBackward, combo)) sendKeyCombo(combo, count);
      break;
    }
    case Action::None:
    case Action::Volume:
    case Action::Brightness:
      break;
  }
}

}  // namespace

ActionWorker::ActionWorker(HWND ui) : ui_(ui) {}

ActionWorker::~ActionWorker() { stop(); }

void ActionWorker::start() {
  if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
}

void ActionWorker::stop() {
  if (!thread_.joinable()) return;
  push(Command{});  // Quit
  thread_.join();
}

void ActionWorker::beginLevel(uint64_t gesture, Action action, Edge edge, POINT cursor) {
  Command c;
  c.kind = Command::Kind::Begin;
  c.gesture = gesture;
  c.action = action;
  c.edge = edge;
  c.cursor = cursor;
  push(std::move(c));
}

void ActionWorker::updateLevel(uint64_t gesture, double change) {
  Command c;
  c.kind = Command::Kind::Update;
  c.gesture = gesture;
  c.change = change;
  push(std::move(c));
}

void ActionWorker::endLevel(uint64_t gesture) {
  Command c;
  c.kind = Command::Kind::End;
  c.gesture = gesture;
  push(std::move(c));
}

void ActionWorker::cancelLevel(uint64_t gesture) {
  Command c;
  c.kind = Command::Kind::Cancel;
  c.gesture = gesture;
  push(std::move(c));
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

void ActionWorker::step(Action action, Edge edge, int steps, int net,
                        const std::string& keyForward, const std::string& keyBackward) {
  Command c;
  c.kind = Command::Kind::Step;
  c.action = action;
  c.edge = edge;
  c.steps = steps;
  c.net = net;
  c.keyForward = keyForward;
  c.keyBackward = keyBackward;
  push(std::move(c));
}

void ActionWorker::push(Command c) {
  {
    std::lock_guard lock(mutex_);
    // Updates carry the total change, so a newer one makes a queued one pointless.
    if (c.kind == Command::Kind::Update && !queue_.empty() &&
        queue_.back().kind == Command::Kind::Update && queue_.back().gesture == c.gesture) {
      queue_.back() = std::move(c);
    } else {
      queue_.push_back(std::move(c));
    }
  }
  cv_.notify_one();
}

void ActionWorker::run() {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    VolumeControl volume;
    BrightnessControl brightness;
    struct {
      uint64_t gesture = 0;
      Action action = Action::None;
      Edge edge = Edge::Bottom;
      bool ok = false;
      double base = 0;
      bool muted = false;       // now
      bool wasMuted = false;    // when the gesture started
    } level;

    for (;;) {
      Command c;
      {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [this] { return !queue_.empty(); });
        c = std::move(queue_.front());
        queue_.pop_front();
      }
      if (c.kind == Command::Kind::Quit) break;

      switch (c.kind) {
        case Command::Kind::Begin: {
          volume.close();
          brightness.close();
          level = {};
          level.gesture = c.gesture;
          level.action = c.action;
          level.edge = c.edge;
          if (c.action == Action::Volume) level.ok = volume.open(level.base, level.muted);
          if (c.action == Action::Brightness) level.ok = brightness.open(c.cursor, level.base);
          level.wasMuted = level.muted;
          OsdInfo info;
          info.action = c.action;
          info.edge = c.edge;
          info.available = level.ok;
          info.level = level.base;
          info.muted = level.muted;
          report(info);
          break;
        }
        case Command::Kind::Update: {
          if (c.gesture != level.gesture || !level.ok) break;
          const double target = std::clamp(level.base + c.change, 0.0, 1.0);
          if (level.action == Action::Volume) {
            const bool unmute = level.muted && target > level.base;
            volume.set(target, unmute);
            if (unmute) level.muted = false;
          } else {
            brightness.set(target);
          }
          OsdInfo info;
          info.action = level.action;
          info.edge = level.edge;
          info.level = target;
          info.muted = level.muted;
          report(info);
          break;
        }
        case Command::Kind::End:
          if (c.gesture == level.gesture) {
            volume.close();
            brightness.close();
            level = {};
          }
          break;
        case Command::Kind::Cancel: {
          if (c.gesture != level.gesture) break;
          if (level.ok) {
            if (level.action == Action::Volume) {
              volume.set(level.base, false);
              if (level.wasMuted && !level.muted) volume.setMute(true);
            } else {
              brightness.set(level.base);
            }
          }
          OsdInfo info;
          info.action = level.action;
          info.edge = level.edge;
          info.cancelled = true;
          report(info);
          volume.close();
          brightness.close();
          level = {};
          break;
        }
        case Command::Kind::Step: {
          performStep(c.action, c.steps, c.keyForward, c.keyBackward);
          OsdInfo info;
          info.action = c.action;
          info.edge = c.edge;
          info.steps = c.net;
          report(info);
          break;
        }
        case Command::Kind::Quit:
          break;
      }
    }
  }
  CoUninitialize();
}

}  // namespace touchi
