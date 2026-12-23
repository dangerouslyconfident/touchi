// touchi for Linux: edge gestures for any multitouch touchpad.
//
//   touchi                 run (in the foreground; the systemd user service starts it at sign-in)
//   touchi --list          the touchpads and keyboards touchi can see, and whether it can send keys
//   touchi --live [secs]   print contacts and the gestures they make; nothing is sent
//   touchi --enable / --disable / --toggle   switch gestures on or off; a running copy follows
//   touchi --config FILE   use FILE instead of ~/.config/touchi/settings.ini
//   touchi --version
//
// It reads the touchpad through evdev alongside the desktop (nothing is
// grabbed), runs the same gesture engine as on Windows, and acts by pressing
// keys on a virtual keyboard: volume and brightness keys, arrows, media keys,
// Ctrl+Tab and so on. The desktop does the rest and shows its own popups.
// It sleeps in epoll_wait until a device or the settings file has something,
// so it uses no CPU while you're not touching the pad.
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/gesture.hpp"
#include "core/gesture_actions.hpp"
#include "core/scroll_coaster.hpp"
#include "core/settings.hpp"
#include "linux/evdev_device.hpp"
#include "linux/virtual_keyboard.hpp"

namespace fs = std::filesystem;

namespace touchi {
namespace {

// Volume and brightness change by one key press per this many points: the
// step most desktops use. The desktop decides what each press really does.
constexpr double kLevelStepPercent = 5;

constexpr const char* kPermissionHint =
    "touchi needs access to the touchpad and to /dev/uinput. Install the udev rule:\n"
    "  sudo cp packaging/linux/70-touchi.rules /etc/udev/rules.d/\n"
    "  sudo udevadm control --reload && sudo udevadm trigger\n"
    "then sign out and back in. See the README's Linux section.";

__attribute__((format(printf, 1, 2))) void say(const char* format, ...) {
  std::va_list args;
  va_start(args, format);
  std::fputs("touchi: ", stderr);
  std::vfprintf(stderr, format, args);
  std::fputc('\n', stderr);
  va_end(args);
}

double nowMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
}

fs::path defaultConfigPath() {
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] == '/')
    return fs::path(xdg) / "touchi" / "settings.ini";
  if (const char* home = std::getenv("HOME"); home && home[0])
    return fs::path(home) / ".config" / "touchi" / "settings.ini";
  return "settings.ini";
}

// Ctrl+Alt+arrows switch workspaces in GNOME, Cinnamon, Xfce and MATE;
// KDE Plasma uses Meta+Ctrl+arrows.
LinuxKeyCombo desktopKeys(bool forward) {
  static const bool kde = [] {
    const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
    std::string d = desktop ? desktop : "";
    for (char& c : d) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return d.find("kde") != std::string::npos;
  }();
  LinuxKeyCombo k;
  k.code = forward ? KEY_RIGHT : KEY_LEFT;
  k.ctrl = true;
  (kde ? k.super : k.alt) = true;
  return k;
}

// Carries out gesture commands by pressing keys and turning a wheel.
class KeyActions {
 public:
  KeyActions(VirtualKeyboard& keys, VirtualMouse& mouse) : keys_(keys), mouse_(mouse) {}
  void run(const ActionCommand& c, const EdgeSettings& edge);
  // While the app switcher holds Alt: how long until it should give up on a
  // lost gesture end and let go (see expire); -1 when nothing is held.
  int msUntilExpiry() const;
  void expire();
  void releaseAll();
  // A quick scroll keeps gliding after the finger lifts: call glide() every
  // few milliseconds while gliding(), and stopGlide() when a finger lands.
  bool gliding() const { return coaster_.gliding(); }
  void glide() { mouse_.scroll(-coaster_.tick(nowMs()), scrollHorizontal_); }
  void stopGlide() { coaster_.stop(); }

 private:
  void levelPresses(int presses);

  VirtualKeyboard& keys_;
  VirtualMouse& mouse_;
  uint64_t gesture_ = 0;
  Action action_ = Action::None;
  int sent_ = 0;  // volume/brightness presses so far in this gesture, negative = down
  bool altHeld_ = false;
  double lastAltMs_ = 0;
  uint64_t scrollGesture_ = 0;
  bool scrollHorizontal_ = false;
  ScrollCoaster coaster_;
};

constexpr double kSwitcherTimeoutMs = 4000;
constexpr int kGlideTickMs = 8;  // how often a gliding scroll moves

void KeyActions::levelPresses(int presses) {
  if (presses == 0) return;
  const bool up = presses > 0;
  // App volume has no key of its own: it changes the system volume here.
  const int code = action_ == Action::Brightness ? (up ? KEY_BRIGHTNESSUP : KEY_BRIGHTNESSDOWN)
                                                 : (up ? KEY_VOLUMEUP : KEY_VOLUMEDOWN);
  keys_.press(code, std::abs(presses));
  sent_ += presses;
}

int KeyActions::msUntilExpiry() const {
  if (!altHeld_) return -1;
  return std::max(0, static_cast<int>(lastAltMs_ + kSwitcherTimeoutMs - nowMs()) + 1);
}

void KeyActions::expire() {
  if (altHeld_ && nowMs() - lastAltMs_ >= kSwitcherTimeoutMs) releaseAll();
}

void KeyActions::releaseAll() {
  if (!altHeld_) return;
  keys_.hold(KEY_LEFTALT, false);
  altHeld_ = false;
}

void KeyActions::run(const ActionCommand& c, const EdgeSettings& edge) {
  switch (c.kind) {
    case ActionCommand::Kind::BeginLevel:
      gesture_ = c.gesture;
      action_ = c.action;
      sent_ = 0;
      break;
    case ActionCommand::Kind::Level:
      if (c.gesture == gesture_)
        levelPresses(static_cast<int>(c.change * 100 / kLevelStepPercent) - sent_);
      break;
    case ActionCommand::Kind::EndLevel:
      if (c.gesture == gesture_) gesture_ = 0;
      break;
    case ActionCommand::Kind::CancelLevel:  // a palm: press the other way as often
      if (c.gesture == gesture_) {
        levelPresses(-sent_);
        gesture_ = 0;
      }
      break;
    case ActionCommand::Kind::Scroll:
      // The page follows the finger, as with two-finger scrolling: sliding
      // up moves it up, which is the wheel turning down.
      if (c.gesture != scrollGesture_) {
        scrollGesture_ = c.gesture;
        scrollHorizontal_ = !runsVertically(c.edge);
        coaster_.stop();
      }
      coaster_.add(c.change, nowMs());
      mouse_.scroll(-c.change, scrollHorizontal_);
      break;
    case ActionCommand::Kind::Finish:
      if (c.action == Action::Scroll && c.gesture == scrollGesture_) {
        if (c.cancelled) coaster_.stop();
        else coaster_.release(nowMs());
      }
      if (c.action == Action::Apps && altHeld_) {
        if (c.cancelled) keys_.press(KEY_ESC);
        releaseAll();
      }
      break;
    case ActionCommand::Kind::Step: {
      const bool forward = c.steps > 0;
      const int count = std::abs(c.steps);
      LinuxKeyCombo combo;
      switch (c.action) {
        case Action::Seek: combo.code = forward ? KEY_RIGHT : KEY_LEFT; break;
        case Action::Tracks: combo.code = forward ? KEY_NEXTSONG : KEY_PREVIOUSSONG; break;
        case Action::Zoom:  // Ctrl+= and Ctrl+-: browsers, GNOME and KDE apps, terminals
          combo.ctrl = true;
          combo.code = forward ? KEY_EQUAL : KEY_MINUS;
          break;
        case Action::Tabs:
          combo.ctrl = true;
          combo.shift = !forward;
          combo.code = KEY_TAB;
          break;
        case Action::Desktops:
          combo = desktopKeys(forward);
          break;
        case Action::Apps:
          // Alt stays down while the finger slides, so the switcher stays open.
          if (!altHeld_) {
            keys_.hold(KEY_LEFTALT, true);
            altHeld_ = true;
          }
          lastAltMs_ = nowMs();
          combo.shift = !forward;
          combo.code = KEY_TAB;
          break;
        case Action::Keys:
          if (!parseLinuxKeyCombo(forward ? edge.keyForward : edge.keyBackward, combo)) return;
          break;
        case Action::None:
        case Action::Volume:
        case Action::Brightness:
        case Action::Scroll:
        case Action::AppVolume:
          return;
      }
      keys_.press(combo, count);
      break;
    }
  }
}

struct Pad {
  std::unique_ptr<evdev::Touchpad> device;
  GestureEngine engine;
  bool down = false;      // something was touching in the last frame
  size_t lastCount = 0;  // --live: contacts in the last printed frame
  int frames = 0;
};

class Daemon {
 public:
  Daemon(fs::path config, bool live) : config_(std::move(config)), live_(live) {}
  ~Daemon();
  int run(double seconds);

 private:
  void reloadSettings(bool first);
  void scan();
  void openDevice(const std::string& path);
  bool isOpen(const std::string& path) const;
  bool wantKeyboards() const;
  void updateKeyboards();
  void updateMouse();
  void watch(int fd);
  void closePad(int fd);
  void onInotify();
  void onFrame(Pad& pad, const std::vector<Contact>& contacts, bool button);
  void onEvent(const GestureEvent& event, const Pad& pad);

  fs::path config_;
  bool live_;
  Settings settings_ = Settings::defaults();
  int epoll_ = -1, signals_ = -1, inotify_ = -1, devWatch_ = -1, configWatch_ = -1;
  std::map<int, Pad> pads_;
  std::map<int, std::unique_ptr<evdev::Keyboard>> keyboards_;
  VirtualKeyboard keys_;
  VirtualMouse mouse_;
  KeyActions actions_{keys_, mouse_};
  GestureActions gestures_;
  double lastTypingMs_ = -1e18;
  bool sawUnreadable_ = false;
  bool warnedKeyboards_ = false;
};

Daemon::~Daemon() {
  for (int fd : {epoll_, signals_, inotify_})
    if (fd >= 0) close(fd);
}

bool Daemon::wantKeyboards() const {
  return settings_.enabled && settings_.typingGuardSeconds > 0;
}

void Daemon::watch(int fd) {
  epoll_event ev{};
  ev.events = EPOLLIN;
  ev.data.fd = fd;
  epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &ev);
}

void Daemon::reloadSettings(bool first) {
  Settings s = Settings::defaults();
  std::error_code ec;
  const bool empty = fs::exists(config_, ec) && fs::file_size(config_, ec) == 0;
  if (!loadSettings(config_, s) || empty) {
    s = Settings::defaults();
    if (first && !live_) {
      if (saveSettings(config_, s)) say("wrote the default settings to %s", config_.c_str());
      else say("couldn't write %s; using the defaults", config_.c_str());
    }
  } else if (!first) {
    say("settings reloaded");
  }
  settings_ = s;
  for (auto& [fd, pad] : pads_) pad.engine.setSettings(settings_);
  updateKeyboards();
  updateMouse();
}

// The virtual mouse only exists while an edge scrolls, so desktops don't list
// a mouse nobody uses.
void Daemon::updateMouse() {
  if (live_ || epoll_ < 0) return;
  bool scrolls = false;
  for (Edge e : kAllEdges) scrolls = scrolls || settings_.edge(e).action == Action::Scroll;
  if (!scrolls) {
    mouse_.close();
    return;
  }
  std::string error;
  if (!mouse_.isOpen() && !mouse_.open(error)) say("%s", error.c_str());
}

bool Daemon::isOpen(const std::string& path) const {
  for (const auto& [fd, pad] : pads_)
    if (pad.device->path() == path) return true;
  for (const auto& [fd, keyboard] : keyboards_)
    if (keyboard->path() == path) return true;
  return false;
}

void Daemon::openDevice(const std::string& path) {
  if (isOpen(path)) return;
  const evdev::Probe probe = evdev::probe(path);
  std::string error;
  switch (probe.kind) {
    case evdev::Kind::Touchpad: {
      auto device = evdev::Touchpad::open(path, error);
      if (!device) {
        say("can't use %s (%s): %s", probe.name.c_str(), path.c_str(), error.c_str());
        return;
      }
      say("using %s (%s): %.0f x %.0f mm%s, %d fingers%s", device->name().c_str(), path.c_str(),
          device->size().width, device->size().height,
          device->sizeMeasured() ? "" : " (estimated)", device->slots(),
          device->reportsPalms() ? ", reports palms" : "");
      const int fd = device->fd();
      Pad& pad = pads_[fd];
      pad.device = std::move(device);
      pad.engine.setSettings(settings_);
      pad.engine.noteTyping(lastTypingMs_);
      watch(fd);
      break;
    }
    case evdev::Kind::Keyboard: {
      if (!wantKeyboards()) return;
      auto keyboard = evdev::Keyboard::open(path, error);
      if (!keyboard) return;
      const int fd = keyboard->fd();
      keyboards_[fd] = std::move(keyboard);
      watch(fd);
      break;
    }
    case evdev::Kind::Unreadable:
      if (probe.error == EACCES || probe.error == EPERM) sawUnreadable_ = true;
      break;
    case evdev::Kind::Other:
      break;
  }
}

void Daemon::scan() {
  for (const std::string& path : evdev::eventNodes()) openDevice(path);
}

// Keyboards are only read for the typing guard: open them while it's on.
void Daemon::updateKeyboards() {
  if (epoll_ < 0) return;
  if (!wantKeyboards()) {
    for (auto& [fd, keyboard] : keyboards_) epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
    keyboards_.clear();
    return;
  }
  if (!keyboards_.empty()) return;
  scan();
  if (keyboards_.empty() && !warnedKeyboards_) {
    warnedKeyboards_ = true;
    say("can't read any keyboard, so \"ignore swipes right after typing\" is off. To turn it on, "
        "uncomment the keyboard line in the udev rule (see the README).");
  }
}

void Daemon::closePad(int fd) {
  auto it = pads_.find(fd);
  if (it == pads_.end()) return;
  for (const GestureEvent& e : it->second.engine.reset().events) onEvent(e, it->second);
  say("%s went away", it->second.device->path().c_str());
  epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
  pads_.erase(it);  // closes it
}

void Daemon::onInotify() {
  alignas(inotify_event) char buffer[4096];
  for (;;) {
    const ssize_t n = read(inotify_, buffer, sizeof buffer);
    if (n <= 0) return;
    for (ssize_t at = 0; at < n;) {
      const auto* e = reinterpret_cast<const inotify_event*>(buffer + at);
      at += static_cast<ssize_t>(sizeof(inotify_event) + e->len);
      const std::string name = e->len ? e->name : "";
      if (e->wd == devWatch_ && name.rfind("event", 0) == 0) {
        // New devices, and ones whose permissions udev has just set.
        openDevice("/dev/input/" + name);
      } else if (e->wd == configWatch_ && name == config_.filename().string()) {
        reloadSettings(false);
      }
    }
  }
}

void Daemon::onFrame(Pad& pad, const std::vector<Contact>& contacts, bool button) {
  // A new touch catches a scroll that is still gliding, as on a phone.
  if (!contacts.empty() && !pad.down) actions_.stopGlide();
  pad.down = !contacts.empty();
  const EngineResult r = pad.engine.update(contacts, button, pad.device->size(), nowMs());
  if (live_) {
    ++pad.frames;
    if (contacts.size() != pad.lastCount || pad.frames % 10 == 0) {
      std::printf("%2zu contact(s)%s", contacts.size(), button ? " [click]" : "");
      for (const Contact& c : contacts) {
        std::printf("  #%u (%.1f, %.1f)", c.id, c.x, c.y);
        if (c.sizeMm > 0) std::printf(" %.0fmm", c.sizeMm);
        if (pad.engine.isPalm(c)) std::printf(" palm");
        if (pad.engine.isResting(c)) std::printf(" resting");
      }
      std::printf("\n");
      pad.lastCount = contacts.size();
    }
    static const char* kTypes[] = {"BEGIN", "move", "END", "CANCEL"};
    for (const GestureEvent& e : r.events)
      std::printf("    %-6s %-11s %+.2f mm  %.0f mm/s\n", kTypes[static_cast<int>(e.type)],
                  edgeName(e.edge), e.travelMm, e.speedMmS);
    std::fflush(stdout);
  }
  for (const GestureEvent& e : r.events) onEvent(e, pad);
}

void Daemon::onEvent(const GestureEvent& event, const Pad& pad) {
  ActionCommand c;
  if (!gestures_.onEvent(event, settings_, pad.device->size(), c)) return;
  if (!live_) actions_.run(c, settings_.edge(c.edge));
}

int Daemon::run(double seconds) {
  epoll_ = epoll_create1(EPOLL_CLOEXEC);
  sigset_t mask;
  sigemptyset(&mask);
  for (int sig : {SIGINT, SIGTERM, SIGHUP}) sigaddset(&mask, sig);
  sigprocmask(SIG_BLOCK, &mask, nullptr);
  signals_ = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
  inotify_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (epoll_ < 0 || signals_ < 0 || inotify_ < 0) {
    say("can't set up: %s", std::strerror(errno));
    return 1;
  }
  watch(signals_);
  watch(inotify_);

  std::error_code ec;
  fs::create_directories(config_.parent_path(), ec);
  reloadSettings(true);
  configWatch_ = inotify_add_watch(inotify_, config_.parent_path().c_str(), IN_CLOSE_WRITE | IN_MOVED_TO);
  devWatch_ = inotify_add_watch(inotify_, "/dev/input", IN_CREATE | IN_ATTRIB);

  if (!live_) {
    std::string error;
    if (!keys_.open(error)) {
      say("%s\n%s", error.c_str(), kPermissionHint);
      return 1;
    }
  }
  scan();
  if (pads_.empty()) {
    say("no touchpad found yet; waiting for one");
    if (sawUnreadable_) say("%s", kPermissionHint);
  }
  if (live_) {
    std::printf("Listening%s. Touch the pad; nothing is sent while listening.\n",
                seconds > 0 ? (" for " + std::to_string(static_cast<int>(seconds)) + " seconds").c_str() : "");
    std::fflush(stdout);
  }

  const double deadline = seconds > 0 ? nowMs() + seconds * 1000 : 0;
  bool quit = false;
  while (!quit) {
    int timeout = actions_.gliding() ? kGlideTickMs : actions_.msUntilExpiry();
    if (deadline > 0) {
      const double left = deadline - nowMs();
      if (left <= 0) break;
      const int untilDeadline = static_cast<int>(left) + 1;
      timeout = timeout < 0 ? untilDeadline : std::min(timeout, untilDeadline);
    }
    epoll_event events[16];
    const int n = epoll_wait(epoll_, events, 16, timeout);
    if (n < 0) {
      if (errno == EINTR) continue;
      say("epoll_wait: %s", std::strerror(errno));
      return 1;
    }
    actions_.expire();
    if (actions_.gliding()) actions_.glide();
    for (int i = 0; i < n; ++i) {
      const int fd = events[i].data.fd;
      if (fd == signals_) {
        signalfd_siginfo info{};
        while (read(signals_, &info, sizeof info) == static_cast<ssize_t>(sizeof info)) {
          if (info.ssi_signo == SIGHUP) reloadSettings(false);
          else quit = true;
        }
      } else if (fd == inotify_) {
        onInotify();
      } else if (auto pad = pads_.find(fd); pad != pads_.end()) {
        Pad& p = pad->second;
        if (!p.device->read([&](const std::vector<Contact>& contacts, bool button) {
              onFrame(p, contacts, button);
            }))
          closePad(fd);
      } else if (auto keyboard = keyboards_.find(fd); keyboard != keyboards_.end()) {
        bool typed = false;
        const bool alive = keyboard->second->read(typed);
        if (typed) {
          lastTypingMs_ = nowMs();
          for (auto& [padFd, p] : pads_) p.engine.noteTyping(lastTypingMs_);
          if (live_) std::printf("    (typing: swipes ignored for a moment)\n");
        }
        if (!alive) {
          epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
          keyboards_.erase(keyboard);
        }
      }
    }
  }
  // Finish whatever gesture is in progress before going, and let go of any key.
  for (auto& [fd, pad] : pads_)
    for (const GestureEvent& e : pad.engine.reset().events) onEvent(e, pad);
  actions_.releaseAll();
  return 0;
}

int list(const fs::path& config) {
  std::printf("Touchpads\n");
  int pads = 0, unreadable = 0;
  std::vector<std::pair<std::string, std::string>> keyboards;
  for (const std::string& path : evdev::eventNodes()) {
    const evdev::Probe probe = evdev::probe(path);
    if (probe.kind == evdev::Kind::Unreadable) ++unreadable;
    if (probe.kind == evdev::Kind::Keyboard) keyboards.emplace_back(path, probe.name);
    if (probe.kind != evdev::Kind::Touchpad) continue;
    std::string error;
    auto pad = evdev::Touchpad::open(path, error);
    if (!pad) {
      std::printf("  %s  %s: %s\n", path.c_str(), probe.name.c_str(), error.c_str());
      continue;
    }
    ++pads;
    std::printf("  %s  %s\n", path.c_str(), pad->name().c_str());
    std::printf("    size %.1f x %.1f mm (%s), %d fingers, palms %s, contact sizes %s\n",
                pad->size().width, pad->size().height,
                pad->sizeMeasured() ? "reported by the driver" : "estimated", pad->slots(),
                pad->reportsPalms() ? "reported" : "not reported",
                pad->reportsSize() ? "reported" : "not reported");
  }
  if (pads == 0) std::printf("  none found\n");

  std::printf("\nKeyboards (for \"ignore swipes right after typing\")\n");
  for (const auto& [path, name] : keyboards) std::printf("  %s  %s\n", path.c_str(), name.c_str());
  if (keyboards.empty()) std::printf("  none readable\n");
  if (unreadable > 0)
    std::printf("\n%d input device(s) can't be read with your permissions.\n", unreadable);

  std::printf("\nSending keys\n");
  const int uinput = ::open("/dev/uinput", O_WRONLY | O_CLOEXEC);
  if (uinput >= 0) {
    std::printf("  /dev/uinput: ok\n");
    close(uinput);
  } else {
    std::printf("  /dev/uinput: %s\n", std::strerror(errno));
  }
  std::printf("\nSettings file\n  %s\n", config.c_str());
  if (pads == 0 || uinput < 0) std::printf("\n%s\n", kPermissionHint);
  return pads > 0 && uinput >= 0 ? 0 : 1;
}

// Turns gestures on or off in the settings file. A running copy notices the
// file change and follows, so this works from a keyboard shortcut.
int changeEnabled(const fs::path& config, int how) {
  Settings s = Settings::defaults();
  loadSettings(config, s);
  s.enabled = how == 2 ? !s.enabled : how == 1;
  if (!saveSettings(config, s)) {
    say("couldn't write %s", config.c_str());
    return 1;
  }
  std::printf("edge gestures %s\n", s.enabled ? "on" : "off");
  return 0;
}

int usage(int code) {
  std::printf(
      "touchi %s: edge gestures for your touchpad\n\n"
      "  touchi                 run (the systemd user service starts it at sign-in)\n"
      "  touchi --list          show the touchpads and keyboards touchi can see\n"
      "  touchi --live [secs]   print contacts and gestures without sending anything\n"
      "  touchi --enable | --disable | --toggle\n"
      "                         turn edge gestures on or off (the running copy follows)\n"
      "  touchi --config FILE   use FILE instead of ~/.config/touchi/settings.ini\n"
      "  touchi --version\n",
      TOUCHI_VERSION);
  return code;
}

}  // namespace
}  // namespace touchi

int main(int argc, char** argv) {
  using namespace touchi;
  fs::path config = defaultConfigPath();
  bool live = false, listOnly = false;
  int setEnabled = -1;  // 0 off, 1 on, 2 toggle
  double seconds = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--live") {
      live = true;
      if (i + 1 < argc && argv[i + 1][0] != '-') seconds = std::atof(argv[++i]);
    } else if (arg == "--list") {
      listOnly = true;
    } else if (arg == "--enable" || arg == "--disable" || arg == "--toggle") {
      setEnabled = arg == "--enable" ? 1 : arg == "--disable" ? 0 : 2;
    } else if (arg == "--config" && i + 1 < argc) {
      config = argv[++i];
    } else if (arg == "--version") {
      std::printf("touchi %s\n", TOUCHI_VERSION);
      return 0;
    } else if (arg == "--help" || arg == "-h") {
      return usage(0);
    } else {
      std::fprintf(stderr, "touchi: unknown option %s\n\n", arg.c_str());
      return usage(2);
    }
  }
  if (listOnly) return list(config);
  if (setEnabled >= 0) return changeEnabled(config, setEnabled);
  Daemon daemon(config, live);
  return daemon.run(seconds);
}
