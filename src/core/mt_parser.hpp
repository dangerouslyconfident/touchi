#pragma once

// Assembles Linux evdev multitouch events (protocol B, used by every modern
// touchpad driver) into frames of contacts in millimetres. Pure logic with the
// kernel's stable event numbers copied in, so it builds and is tested anywhere;
// src/linux reads the device and feeds it.
#include <cstdint>
#include <vector>

#include "core/gesture.hpp"

namespace touchi::evdev {

// From linux/input-event-codes.h (stable kernel ABI). Named differently from
// the kernel's macros so both can be included together.
inline constexpr uint16_t kEvSyn = 0x00, kEvKey = 0x01, kEvAbs = 0x03;
inline constexpr uint16_t kSynReport = 0, kSynDropped = 3;
inline constexpr uint16_t kBtnLeft = 0x110, kBtnRight = 0x111, kBtnMiddle = 0x112;
inline constexpr uint16_t kAbsMtSlot = 0x2f, kAbsMtPositionX = 0x35, kAbsMtPositionY = 0x36,
                          kAbsMtToolType = 0x37, kAbsMtTrackingId = 0x39,
                          kAbsMtTouchMajor = 0x30;
inline constexpr int32_t kMtToolPalm = 2;

struct Axis {
  int32_t min = 0;
  int32_t max = 0;
  int32_t resolution = 0;  // units per mm; 0 if the driver doesn't say
};

class MtParser {
 public:
  // From the device's absinfo: the X/Y axes, how many slots, the slot that is
  // current when reading starts and, if the device has one, the contact size
  // axis (ABS_MT_TOUCH_MAJOR), which lets big contacts count as palms.
  void configure(Axis x, Axis y, int slots, int currentSlot = 0, Axis major = {});
  PadSize size() const { return size_; }
  bool sizeMeasured() const { return measured_; }

  // Feeds one input event. Returns true at the end of a frame (SYN_REPORT),
  // after which contacts() and button() describe the pad.
  bool feed(uint16_t type, uint16_t code, int32_t value);
  const std::vector<Contact>& contacts() const { return contacts_; }
  bool button() const { return buttons_ != 0; }
  // True for the frame that ends an overflow (SYN_DROPPED): events were lost,
  // so call setSlot() for every slot with the device's current state.
  bool needsResync() const { return resync_; }
  void setSlot(int slot, int32_t trackingId, int32_t x, int32_t y, bool palm, int32_t major = 0);
  void setButton(bool down) { buttons_ = down ? 1 : 0; }
  void setCurrentSlot(int slot) { current_ = slot; }
  // After setSlot()/setButton(): makes contacts() describe the new state.
  void rebuild() { buildFrame(); }

 private:
  struct Slot {
    int32_t trackingId = -1;  // -1: nothing touching
    int32_t x = 0, y = 0;
    bool palm = false;
    int32_t major = 0;
  };
  Slot* slot();
  void buildFrame();

  Axis x_, y_;
  double majorPerMm_ = 0;  // contact size units per mm; 0 = sizes unknown
  PadSize size_{105, 70};
  bool measured_ = false;
  std::vector<Slot> slots_;
  int current_ = 0;
  unsigned buttons_ = 0;  // bit per button
  bool dropping_ = false;
  bool resync_ = false;
  std::vector<Contact> contacts_;
};

}  // namespace touchi::evdev
