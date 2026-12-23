#pragma once

namespace touchi {

// Keeps a scroll gliding for a moment after a quick flick lifts off, slowing
// down as it goes, the way two-finger scrolling and phones do. Pure logic:
// feed it the scrolling as it happens, then after the lift ask it on each
// tick how far to scroll. A new touch should stop() it.
class ScrollCoaster {
 public:
  struct Tuning {
    double minStartPerSecond = 10;  // slower than this when the finger lifts: no glide
    double stopPerSecond = 1.5;     // the glide ends below this speed
    double decayMs = 330;           // speed falls by e (about 2.7x) this often
    double maxMs = 2500;            // and never lasts longer than this
    double pauseMs = 70;            // a finger that stopped this long before lifting stopped
    double smoothingMs = 40;        // how quickly the speed estimate follows the finger
  };

  void setTuning(const Tuning& tuning) { tuning_ = tuning; }

  // The finger scrolled `notches` (any unit: the glide comes out in the same one).
  void add(double notches, double nowMs);
  // The finger lifted. True if it was moving fast enough to glide.
  bool release(double nowMs);
  // While gliding: how far to scroll now, since the last tick or the release.
  // Returns 0 and stops once it has slowed to a stop.
  double tick(double nowMs);
  void stop();

  bool gliding() const { return gliding_; }
  double velocity() const { return velocity_; }  // per second

 private:
  Tuning tuning_;
  double velocity_ = 0;
  double lastMs_ = 0;
  double releasedMs_ = 0;
  bool moving_ = false;  // add() has been called since the last stop
  bool gliding_ = false;
};

}  // namespace touchi
