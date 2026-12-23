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
  // Presses or releases one key and leaves it so, e.g. Alt held across several Tabs.
  void hold(int code, bool down);

 private:
  void emit(int type, int code, int value);
  int fd_ = -1;
};

// Scrolls through a virtual mouse of its own, so the keyboard stays a plain
// keyboard. Smooth where the kernel and desktop support high-resolution
// wheels, a notch at a time elsewhere. Only created when an edge scrolls.
class VirtualMouse {
 public:
  static constexpr const char* kName = "touchi virtual mouse";

  ~VirtualMouse() { close(); }
  bool open(std::string& error);
  void close();
  bool isOpen() const { return fd_ >= 0; }

  // Turns the wheel by `notches` (fractions are kept for later): positive is
  // up, or right for the horizontal wheel.
  void scroll(double notches, bool horizontal);

 private:
  void emit(int type, int code, int value);
  int fd_ = -1;
  double pending_[2] = {};  // high-resolution units not sent yet, per wheel
  int sinceNotch_[2] = {};  // high-resolution units sent since the last whole notch
};

}  // namespace touchi
