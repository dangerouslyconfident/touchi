#include "linux/virtual_keyboard.hpp"

#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>

namespace touchi {
namespace {

struct NamedKey {
  int code;
  const char* name;
};

// The names Windows uses (src/win/keys.cpp), so one settings file works on both.
constexpr NamedKey kNamedKeys[] = {
    {KEY_BACKSPACE, "Backspace"}, {KEY_TAB, "Tab"}, {KEY_ENTER, "Enter"},
    {KEY_PAUSE, "Pause"}, {KEY_CAPSLOCK, "CapsLock"}, {KEY_ESC, "Esc"},
    {KEY_SPACE, "Space"}, {KEY_PAGEUP, "PageUp"}, {KEY_PAGEDOWN, "PageDown"},
    {KEY_END, "End"}, {KEY_HOME, "Home"}, {KEY_LEFT, "Left"},
    {KEY_UP, "Up"}, {KEY_RIGHT, "Right"}, {KEY_DOWN, "Down"},
    {KEY_SYSRQ, "PrintScreen"}, {KEY_INSERT, "Insert"}, {KEY_DELETE, "Delete"},
    {KEY_COMPOSE, "Menu"}, {KEY_KPASTERISK, "NumMultiply"}, {KEY_KPPLUS, "NumPlus"},
    {KEY_KPMINUS, "NumMinus"}, {KEY_KPDOT, "NumDecimal"}, {KEY_KPSLASH, "NumDivide"},
    {KEY_NUMLOCK, "NumLock"}, {KEY_SCROLLLOCK, "ScrollLock"}, {KEY_BACK, "BrowserBack"},
    {KEY_FORWARD, "BrowserForward"}, {KEY_REFRESH, "BrowserRefresh"},
    {KEY_HOMEPAGE, "BrowserHome"}, {KEY_MUTE, "VolumeMute"}, {KEY_VOLUMEDOWN, "VolumeDown"},
    {KEY_VOLUMEUP, "VolumeUp"}, {KEY_NEXTSONG, "MediaNext"}, {KEY_PREVIOUSSONG, "MediaPrev"},
    {KEY_STOPCD, "MediaStop"}, {KEY_PLAYPAUSE, "MediaPlayPause"},
    {KEY_SEMICOLON, "Semicolon"}, {KEY_EQUAL, "Plus"}, {KEY_COMMA, "Comma"},
    {KEY_MINUS, "Minus"}, {KEY_DOT, "Period"}, {KEY_SLASH, "Slash"},
    {KEY_GRAVE, "Backquote"}, {KEY_LEFTBRACE, "LBracket"}, {KEY_BACKSLASH, "Backslash"},
    {KEY_RIGHTBRACE, "RBracket"}, {KEY_APOSTROPHE, "Quote"},
    {KEY_BRIGHTNESSUP, "BrightnessUp"}, {KEY_BRIGHTNESSDOWN, "BrightnessDown"},
};

constexpr int kLetters[26] = {KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I,
                              KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R,
                              KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
constexpr int kDigits[10] = {KEY_0, KEY_1, KEY_2, KEY_3, KEY_4,
                             KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
constexpr int kKeypadDigits[10] = {KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4,
                                   KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9};
constexpr int kFunctionKeys[24] = {
    KEY_F1,  KEY_F2,  KEY_F3,  KEY_F4,  KEY_F5,  KEY_F6,  KEY_F7,  KEY_F8,
    KEY_F9,  KEY_F10, KEY_F11, KEY_F12, KEY_F13, KEY_F14, KEY_F15, KEY_F16,
    KEY_F17, KEY_F18, KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24};

bool iequals(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

// A whole number, and nothing else.
bool parseInt(std::string_view s, int& out) {
  if (s.empty() || s.size() > 4) return false;
  int n = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    n = n * 10 + (c - '0');
  }
  out = n;
  return true;
}

bool parseKeyName(std::string_view name, int& code) {
  if (name.size() == 1) {
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    if (c >= 'A' && c <= 'Z') return code = kLetters[c - 'A'], true;
    if (c >= '0' && c <= '9') return code = kDigits[c - '0'], true;
  }
  for (const NamedKey& k : kNamedKeys)
    if (iequals(name, k.name)) return code = k.code, true;
  int n = 0;
  if (name.size() >= 2 && (name[0] == 'F' || name[0] == 'f') && parseInt(name.substr(1), n) &&
      n >= 1 && n <= 24)
    return code = kFunctionKeys[n - 1], true;
  if (name.size() == 4 && iequals(name.substr(0, 3), "num") && parseInt(name.substr(3), n))
    return code = kKeypadDigits[n], true;
  // Escape hatch: a raw Linux key code, e.g. KEY113.
  if (name.size() > 3 && iequals(name.substr(0, 3), "key") && parseInt(name.substr(3), n) &&
      n > 0 && n < KEY_MAX)
    return code = n, true;
  return false;
}

}  // namespace

bool parseLinuxKeyCombo(std::string_view text, LinuxKeyCombo& out) {
  LinuxKeyCombo combo;
  text = trim(text);
  if (text.empty()) return false;
  while (!text.empty()) {
    const size_t plus = text.find('+');
    const std::string_view part = trim(text.substr(0, plus));
    text = plus == std::string_view::npos ? std::string_view{} : text.substr(plus + 1);
    if (iequals(part, "ctrl") || iequals(part, "control")) combo.ctrl = true;
    else if (iequals(part, "shift")) combo.shift = true;
    else if (iequals(part, "alt")) combo.alt = true;
    else if (iequals(part, "win") || iequals(part, "super") || iequals(part, "meta")) combo.super = true;
    else if (combo.code != 0 || !parseKeyName(part, combo.code)) return false;
  }
  if (combo.code == 0) return false;
  out = combo;
  return true;
}

VirtualKeyboard::~VirtualKeyboard() {
  if (fd_ >= 0) {
    ioctl(fd_, UI_DEV_DESTROY);
    close(fd_);
  }
}

bool VirtualKeyboard::open(std::string& error) {
  if (fd_ >= 0) return true;
  const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    error = std::string("can't open /dev/uinput: ") + std::strerror(errno);
    return false;
  }
  bool ok = ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 && ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0;
  // Every ordinary key: codes below 256 cover letters, F1-F24, media and brightness keys.
  for (int code = 1; ok && code < 256; ++code) ok = ioctl(fd, UI_SET_KEYBIT, code) == 0;

  uinput_setup setup{};
  setup.id.bustype = BUS_VIRTUAL;
  setup.id.vendor = 0x7463;  // "tc"
  setup.id.product = 0x0001;
  setup.id.version = 1;
  std::strncpy(setup.name, kName, UINPUT_MAX_NAME_SIZE - 1);
  ok = ok && ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0;
  if (!ok) {
    error = std::string("can't create the virtual keyboard: ") + std::strerror(errno);
    close(fd);
    return false;
  }
  fd_ = fd;
  return true;
}

void VirtualKeyboard::emit(int type, int code, int value) {
  input_event ev{};
  ev.type = static_cast<__u16>(type);
  ev.code = static_cast<__u16>(code);
  ev.value = value;
  // A short write only happens if the kernel's queue is full; dropping a key then is fine.
  [[maybe_unused]] const ssize_t written = write(fd_, &ev, sizeof ev);
}

void VirtualKeyboard::press(const LinuxKeyCombo& combo, int times) {
  if (fd_ < 0 || combo.code == 0 || times <= 0) return;
  const int mods[] = {combo.ctrl ? KEY_LEFTCTRL : 0, combo.shift ? KEY_LEFTSHIFT : 0,
                      combo.alt ? KEY_LEFTALT : 0, combo.super ? KEY_LEFTMETA : 0};
  for (int m : mods)
    if (m) emit(EV_KEY, m, 1);
  if (mods[0] || mods[1] || mods[2] || mods[3]) emit(EV_SYN, SYN_REPORT, 0);
  for (int i = 0; i < times; ++i) {
    emit(EV_KEY, combo.code, 1);
    emit(EV_SYN, SYN_REPORT, 0);
    emit(EV_KEY, combo.code, 0);
    emit(EV_SYN, SYN_REPORT, 0);
  }
  for (int i = 3; i >= 0; --i)
    if (mods[i]) emit(EV_KEY, mods[i], 0);
  if (mods[0] || mods[1] || mods[2] || mods[3]) emit(EV_SYN, SYN_REPORT, 0);
}

void VirtualKeyboard::press(int code, int times) {
  LinuxKeyCombo combo;
  combo.code = code;
  press(combo, times);
}

void VirtualKeyboard::hold(int code, bool down) {
  if (fd_ < 0 || code == 0) return;
  emit(EV_KEY, code, down ? 1 : 0);
  emit(EV_SYN, SYN_REPORT, 0);
}

bool VirtualMouse::open(std::string& error) {
  if (fd_ >= 0) return true;
  const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    error = std::string("can't open /dev/uinput: ") + std::strerror(errno);
    return false;
  }
  // Pointer motion and a button too: without them udev and libinput don't
  // take it for a mouse, and its wheel would be ignored. It never moves.
  bool ok = ioctl(fd, UI_SET_EVBIT, EV_REL) == 0 && ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 &&
            ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0 && ioctl(fd, UI_SET_KEYBIT, BTN_LEFT) == 0 &&
            ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT) == 0;
  for (int code : {REL_X, REL_Y, REL_WHEEL, REL_HWHEEL})
    ok = ok && ioctl(fd, UI_SET_RELBIT, code) == 0;
#ifdef REL_WHEEL_HI_RES
  for (int code : {REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES})
    ok = ok && ioctl(fd, UI_SET_RELBIT, code) == 0;
#endif
  uinput_setup setup{};
  setup.id.bustype = BUS_VIRTUAL;
  setup.id.vendor = 0x7463;
  setup.id.product = 0x0002;
  setup.id.version = 1;
  std::strncpy(setup.name, kName, UINPUT_MAX_NAME_SIZE - 1);
  ok = ok && ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0;
  if (!ok) {
    error = std::string("can't create the virtual mouse: ") + std::strerror(errno);
    ::close(fd);
    return false;
  }
  fd_ = fd;
  return true;
}

void VirtualMouse::close() {
  if (fd_ < 0) return;
  ioctl(fd_, UI_DEV_DESTROY);
  ::close(fd_);
  fd_ = -1;
}

void VirtualMouse::emit(int type, int code, int value) {
  input_event ev{};
  ev.type = static_cast<__u16>(type);
  ev.code = static_cast<__u16>(code);
  ev.value = value;
  [[maybe_unused]] const ssize_t written = write(fd_, &ev, sizeof ev);
}

void VirtualMouse::scroll(double notches, bool horizontal) {
  if (fd_ < 0) return;
  const int w = horizontal ? 1 : 0;
  pending_[w] += notches * 120;  // 120 units to a notch, as the kernel counts them
  const int units = static_cast<int>(pending_[w]);  // toward zero: the rest waits
  if (units == 0) return;
  pending_[w] -= units;
#ifdef REL_WHEEL_HI_RES
  emit(EV_REL, horizontal ? REL_HWHEEL_HI_RES : REL_WHEEL_HI_RES, units);
#endif
  // Programs that only know whole notches get one each time 120 units add up.
  sinceNotch_[w] += units;
  const int whole = sinceNotch_[w] / 120;
  if (whole != 0) {
    emit(EV_REL, horizontal ? REL_HWHEEL : REL_WHEEL, whole);
    sinceNotch_[w] -= whole * 120;
  }
  emit(EV_SYN, SYN_REPORT, 0);
}

}  // namespace touchi
