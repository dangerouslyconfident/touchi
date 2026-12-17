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
};

struct TouchFrame {
  std::vector<Contact> contacts;  // confident fingers that are touching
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

  // Parses and caches the device's description; nullptr if it is not a usable touchpad.
  const TouchpadInfo* info(HANDLE device);

  using FrameHandler = std::function<void(const TouchpadInfo&, const TouchFrame&)>;
  void onRawInput(HRAWINPUT input, const FrameHandler& handler);
  void forget(HANDLE device);

 private:
  struct Device;
  Device* device(HANDLE handle);

  std::map<HANDLE, std::unique_ptr<Device>> devices_;
  std::vector<BYTE> buffer_;
};

}  // namespace touchi
