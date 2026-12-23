#pragma once

#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/gesture.hpp"

namespace touchi {

struct TouchpadInfo {
  HANDLE handle = nullptr;
  std::wstring name;
  std::wstring path;
  PadSize size;
  bool sizeMeasured = false;  // physical size came from the device; otherwise estimated
  long logicalWidth = 0;
  long logicalHeight = 0;
  int fingerSlots = 0;        // contacts per report
  bool hasConfidence = false; // device flags palms
  bool hasContactCount = false;
  bool hasContactSize = false; // reports each contact's width and height
  bool fastPath = false;       // reports are read directly, not through HidP (see touchpad.cpp)
};

struct TouchFrame {
  std::vector<Contact> contacts;  // everything touching; palms are flagged
  bool button = false;            // the pad's physical button is pressed
};

// Reads Windows Precision Touchpads (HID usage page 0x0D, usage 0x05) through
// raw input. Every precision touchpad describes itself the same way, so this
// works whatever the vendor: finger positions come back in millimetres.
class TouchpadReader {
 public:
  TouchpadReader();
  ~TouchpadReader();

  static std::vector<HANDLE> findTouchpads();
  // Delivers touchpad reports to `hwnd` as WM_INPUT even when it is in the background.
  static bool registerWindow(HWND hwnd);
  // Also delivers key presses, for palm rejection's typing guard. Only the
  // fact that a key went down is used, never which key.
  static bool watchKeyboard(HWND hwnd, bool on);

  // Parses and caches the device's description; nullptr if it is not a usable touchpad.
  const TouchpadInfo* info(HANDLE device);

  using FrameHandler = std::function<void(const TouchpadInfo&, const TouchFrame&)>;
  enum class Input { Other, Touchpad, KeyPress };
  // Reads one WM_INPUT. Touchpad frames go to `handler`; a key press (on a real
  // keyboard, not a modifier on its own) is reported as KeyPress.
  Input onRawInput(HRAWINPUT input, const FrameHandler& handler);
  void forget(HANDLE device);

  // Times reading `frames` made-up one-finger reports through HidP and directly,
  // in nanoseconds per report. False if the device has no direct path.
  bool benchmark(HANDLE device, int frames, double& hidpNs, double& fastNs);

 private:
  struct Device;
  Device* device(HANDLE handle);
  void decode(Device& device, BYTE* report, ULONG size, const FrameHandler& handler,
              bool forceHidP);

  std::map<HANDLE, std::unique_ptr<Device>> devices_;
  std::vector<BYTE> buffer_;
};

}  // namespace touchi
