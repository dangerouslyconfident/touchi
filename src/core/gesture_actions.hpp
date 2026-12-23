#pragma once

#include <cstdint>

#include "core/gesture.hpp"
#include "core/settings.hpp"

namespace touchi {

// What a gesture should do, worked out from the engine's events and the edge's
// settings. Platform-independent: each platform carries the commands out.
struct ActionCommand {
  enum class Kind {
    BeginLevel,   // continuous action starts: remember the current level
    Level,        // continuous action: set it to start + change
    EndLevel,     // continuous action finished
    CancelLevel,  // continuous action was a palm: put the level back
    Step,         // stepped action: do it `steps` times (negative = backward)
    Scroll,       // smooth action: scroll by `change` wheel notches (negative = backward)
    Finish,       // a stepped or smooth gesture is over (`cancelled`: it was a palm)
  };
  Kind kind = Kind::EndLevel;
  uint64_t gesture = 0;  // ties a gesture's commands together
  Action action = Action::None;
  Edge edge = Edge::Left;
  // Level: total change since BeginLevel, in 0..1 units (0.25 = 25 points).
  // Scroll: wheel notches to scroll now, fractions included.
  double change = 0;
  int steps = 0;  // Step: to do now
  int net = 0;    // Step: total so far in this gesture
  bool cancelled = false;  // Finish
};

// How much a speed-sensitive edge multiplies travel at a given finger speed:
// below 1 for slow, careful slides, above 1 for quick flicks. 1 at about 12 cm/s.
double speedGain(double mmPerSecond);

// Continuous actions (volume, brightness) follow the finger: a swipe along the
// whole edge changes the level by full_swipe_percent. Stepped actions fire once
// per step_mm of travel. Scrolling moves one wheel notch per step_mm, smoothly.
class GestureActions {
 public:
  // Fills `out` and returns true when the event calls for something to happen.
  // `edges` are the edges in use, e.g. an app profile's.
  bool onEvent(const GestureEvent& event, const EdgeSet& edges, PadSize pad, ActionCommand& out);
  bool onEvent(const GestureEvent& event, const Settings& settings, PadSize pad,
               ActionCommand& out) {
    return onEvent(event, settings.edges, pad, out);
  }

 private:
  uint64_t gesture_ = 0;
  uint64_t next_ = 1;
  Action action_ = Action::None;
  Edge edge_ = Edge::Left;
  double travelMm_ = 0;      // continuous: total travel
  double stepTravelMm_ = 0;  // stepped: travel not yet spent on a step
  int net_ = 0;
};

}  // namespace touchi
