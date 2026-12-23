#include "core/scroll_coaster.hpp"

#include <cmath>

namespace touchi {

void ScrollCoaster::add(double notches, double nowMs) {
  gliding_ = false;
  if (!moving_) {
    moving_ = true;
    velocity_ = 0;
    lastMs_ = nowMs;
    return;  // the first amount includes the travel spent deciding: no speed from it
  }
  const double dt = nowMs - lastMs_;
  if (dt <= 0) return;  // same instant: the next one carries the time
  const double instant = notches / dt * 1000;
  velocity_ += (1 - std::exp(-dt / tuning_.smoothingMs)) * (instant - velocity_);
  lastMs_ = nowMs;
}

bool ScrollCoaster::release(double nowMs) {
  const bool fast = moving_ && nowMs - lastMs_ < tuning_.pauseMs &&
                    std::fabs(velocity_) >= tuning_.minStartPerSecond;
  moving_ = false;
  gliding_ = fast;
  if (!fast) velocity_ = 0;
  lastMs_ = releasedMs_ = nowMs;
  return gliding_;
}

double ScrollCoaster::tick(double nowMs) {
  if (!gliding_) return 0;
  const double dt = nowMs - lastMs_;
  if (dt <= 0) return 0;
  // Exact distance under exponential decay over dt, then the slower speed.
  const double decay = std::exp(-dt / tuning_.decayMs);
  const double distance = velocity_ * tuning_.decayMs / 1000 * (1 - decay);
  velocity_ *= decay;
  lastMs_ = nowMs;
  if (std::fabs(velocity_) < tuning_.stopPerSecond || nowMs - releasedMs_ > tuning_.maxMs) stop();
  return distance;
}

void ScrollCoaster::stop() {
  gliding_ = false;
  moving_ = false;
  velocity_ = 0;
}

}  // namespace touchi
