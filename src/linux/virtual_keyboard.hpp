#pragma once

// Sends key presses through a virtual keyboard (uinput). The desktop sees an
// ordinary keyboard, so volume and brightness keys are handled by GNOME, KDE
// and the rest, with their own popups, on Wayland and X11 alike.
#include <string>
#include <string_view>

namespace touchi {

// A key plus modifiers, written like "Ctrl+Shift+Tab" in the settings file:
// the same names as on Windows.
struct LinuxKeyCombo {
  int code = 0;  // KEY_* from linux/input-event-codes.h
  bool ctrl = false;
  bool shift = false;
  bool alt = false;
  bool super = false;  // "Win"
};

bool parseLinuxKeyCombo(std::string_view text, LinuxKeyCombo& out);

class VirtualKeyboard {
 public:
  static constexpr const char* kName = "touchi virtual keyboard";

  ~VirtualKeyboard();
  // Needs write access to /dev/uinput (see packaging/linux/70-touchi.rules).
  bool open(std::string& error);
  bool isOpen() const { return fd_ >= 0; }

  // Presses and releases `code` `times` times, holding the modifiers in `combo`.
  void press(const LinuxKeyCombo& combo, int times = 1);
  void press(int code, int times = 1);

 private:
  void emit(int type, int code, int value);
  int fd_ = -1;
};

}  // namespace touchi
