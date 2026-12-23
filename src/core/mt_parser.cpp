#include "core/mt_parser.hpp"

#include <algorithm>

namespace touchi::evdev {

void MtParser::configure(Axis x, Axis y, int slots, int currentSlot, Axis major) {
  x_ = x;
  y_ = y;
  slots_.assign(static_cast<size_t>(std::clamp(slots, 1, 64)), Slot{});
  current_ = std::clamp(currentSlot, 0, static_cast<int>(slots_.size()) - 1);
  const double w = x.max - x.min, h = y.max - y.min;
  if (x.resolution > 0 && y.resolution > 0 && w > 0 && h > 0) {
    size_ = {w / x.resolution, h / y.resolution};
    measured_ = true;
  } else if (w > 0 && h > 0) {
    // Same guess as on Windows: a typical width and square units.
    size_ = {105, std::clamp(105 * h / w, 40.0, 120.0)};
    measured_ = false;
  }
  // Sizes in mm need the size axis's resolution or, failing that, a measured
  // pad whose X units it shares (as hid-multitouch reports them).
  majorPerMm_ = 0;
  if (major.max > major.min) {
    if (major.resolution > 0) majorPerMm_ = major.resolution;
    else if (x.resolution > 0) majorPerMm_ = x.resolution;
  }
  contacts_.reserve(slots_.size());
}

MtParser::Slot* MtParser::slot() {
  return current_ >= 0 && current_ < static_cast<int>(slots_.size()) ? &slots_[current_] : nullptr;
}

void MtParser::setSlot(int index, int32_t trackingId, int32_t x, int32_t y, bool palm,
                       int32_t major) {
  if (index < 0 || index >= static_cast<int>(slots_.size())) return;
  slots_[index] = {trackingId, x, y, palm, major};
}

bool MtParser::feed(uint16_t type, uint16_t code, int32_t value) {
  if (type == kEvSyn) {
    if (code == kSynDropped) {
      dropping_ = true;
      return false;
    }
    if (code != kSynReport) return false;
    resync_ = dropping_;
    dropping_ = false;
    buildFrame();
    return true;
  }
  if (dropping_) return false;  // the rest of a lost frame

  if (type == kEvKey) {
    if (code == kBtnLeft || code == kBtnRight || code == kBtnMiddle) {
      const unsigned b = 1u << (code - kBtnLeft);
      buttons_ = value ? (buttons_ | b) : (buttons_ & ~b);
    }
    return false;
  }
  if (type != kEvAbs) return false;
  if (code == kAbsMtSlot) {
    current_ = value;
    return false;
  }
  Slot* s = slot();
  if (!s) return false;
  switch (code) {
    case kAbsMtTrackingId:
      s->trackingId = value;
      if (value < 0) {  // lifted: the next touch starts fresh
        s->palm = false;
        s->major = 0;
      }
      break;
    case kAbsMtPositionX: s->x = value; break;
    case kAbsMtPositionY: s->y = value; break;
    case kAbsMtToolType: s->palm = value == kMtToolPalm; break;
    case kAbsMtTouchMajor: s->major = value; break;
  }
  return false;
}

void MtParser::buildFrame() {
  contacts_.clear();
  const double w = x_.max - x_.min, h = y_.max - y_.min;
  if (w <= 0 || h <= 0) return;
  for (const Slot& s : slots_) {
    if (s.trackingId < 0) continue;
    Contact c;
    c.id = static_cast<uint32_t>(s.trackingId);
    c.x = std::clamp((s.x - x_.min) / w, 0.0, 1.0) * size_.width;
    c.y = std::clamp((s.y - y_.min) / h, 0.0, 1.0) * size_.height;
    c.palm = s.palm;
    if (majorPerMm_ > 0 && s.major > 0) c.sizeMm = s.major / majorPerMm_;
    contacts_.push_back(c);
  }
}

}  // namespace touchi::evdev
