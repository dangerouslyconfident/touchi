#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/settings.hpp"

namespace touchi {

// One contact on the pad, in millimetres from the pad's top-left corner.
struct Contact {
  uint32_t id = 0;
  double x = 0;
  double y = 0;
  bool palm = false;  // the touchpad says it isn't a finger (too big, or a resting hand)
  double sizeMm = 0;  // the contact's longest side, if the touchpad reports it (0 = unknown)
};

struct PadSize {
  double width = 0;   // mm
  double height = 0;  // mm
};

struct GestureEvent {
  enum class Type {
    Begin,
    Move,
    End,
    Cancel,  // the finger turned out to be a palm: undo what the gesture did, where possible
  };
  Type type = Type::Begin;
  Edge edge = Edge::Left;
  // Move only: signed travel along the edge since the last event, in mm.
  // Positive means increase / forward (up on the side edges, right on the
  // top and bottom edges, swapped when the edge is inverted).
  double travelMm = 0;
  // Move only: how fast the finger is sliding along the edge, in mm/s, smoothed.
  double speedMmS = 0;
};

// The few events one update can produce, kept inline: updates run for every
// touchpad report, so they shouldn't allocate.
class GestureEvents {
 public:
  void push_back(const GestureEvent& e) {
    if (size_ < kMax) items_[size_++] = e;
  }
  const GestureEvent* begin() const { return items_; }
  const GestureEvent* end() const { return items_ + size_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }
  const GestureEvent& operator[](size_t i) const { return items_[i]; }

 private:
  static constexpr size_t kMax = 4;
  GestureEvent items_[kMax];
  size_t size_ = 0;
};

struct EngineResult {
  GestureEvents events;
  bool suppressPointer = false;  // a finger is on an edge: hold the cursor still
  bool releasePointer = false;   // it was not an edge gesture: give back the held cursor motion
  bool candidateStarted = false; // a finger just landed on an edge (a chance to get ready)
};

// Turns touchpad frames into edge gestures. Platform-independent: after each
// touchpad report, pass the contacts that are down and the time.
//
// A single finger that lands inside an edge zone becomes a candidate. Once it
// has been down for settleMs and moved commitMm, it either commits to the edge
// it is sliding along or, if it is heading anywhere else, is handed back to the
// normal cursor. Any second finger, a click, or lifting the finger ends things.
//
// Palm rejection: contacts the touchpad flags as palms, or reports as larger
// than a fingertip, are ignored, and stay ignored until they lift even if the
// flag comes and goes. A finger that turns into a palm cancels its gesture.
// Touches that start right after typing, or that rest on the edge without
// sliding, never become gestures.
//
// Resting contacts: a contact that has stayed put for a while (a thumb parked
// on the pad, say) doesn't count as a finger, so it doesn't block a swipe with
// another finger. It counts again once it moves.
//
// While a gesture runs, finger travel goes through a small dead band, so the
// sensor's jitter while the finger is still doesn't nudge the level back and forth.
class GestureEngine {
 public:
  enum class State { Idle, Candidate, Active, Passthrough };

  struct Tuning {
    double commitMm = 3.0;    // travel needed before deciding
    double alongRatio = 1.3;  // travel along the edge must beat travel across it by this factor
    // A new touch must be down this long before it can become a gesture.
    // Touchpads need a few reports to recognise a palm, and a landing palm's
    // centre can shift several millimetres while it flattens.
    double settleMs = 60;
    // A touch that sits in the zone this long without committing is resting
    // (often the heel of a hand): it lets go of the pointer and is ignored.
    double restMs = 600;
    // Contacts at least this big are palms, on touchpads that report sizes. 0 = off.
    double palmSizeMm = 25;
    // Another contact that stays within restingMoveMm for restingMs is resting:
    // it is left out of the finger count until it moves wakeMm. wakeMm must stay
    // below commitMm: in a two-finger scroll that starts with one finger paused,
    // that finger has to count again before the other can commit to a swipe.
    double restingMs = 400;
    double restingMoveMm = 1.5;
    double wakeMm = 2;
    // Dead band on the travel along the edge during a gesture.
    double jitterMm = 0.25;
    // How quickly the speed estimate follows the finger.
    double speedTauMs = 40;
  };

  void setSettings(const Settings& settings) { settings_ = settings; }
  // Only the edges change, e.g. for another app's profile.
  void setEdges(const EdgeSet& edges) { settings_.edges = edges; }
  void setTuning(const Tuning& tuning) { tuning_ = tuning; }
  const Settings& settings() const { return settings_; }
  const Tuning& tuning() const { return tuning_; }

  // contacts: everything touching the pad now, palms included (flagged).
  // nowMs: a steady clock in milliseconds.
  EngineResult update(const std::vector<Contact>& contacts, bool buttonDown, PadSize pad,
                      double nowMs);
  // A key was pressed: touches that start within Settings::typingGuardSeconds are ignored.
  void noteTyping(double nowMs) { lastTypingMs_ = nowMs; }
  // Ends whatever is in progress, e.g. when the touchpad goes away.
  EngineResult reset();

  State state() const { return state_; }
  Edge activeEdge() const { return edge_; }
  bool inZone(Edge edge, const Contact& c, PadSize pad) const;
  // True for a contact flagged as a palm now or at any point since it landed.
  bool isPalm(const Contact& c) const;
  // True for a contact that is resting (see the class comment).
  bool isResting(const Contact& c) const;
  // True while the touch being decided on could still become a swipe on `edge`.
  bool candidateFor(Edge edge) const {
    return state_ == State::Candidate && (candidates_ & (1u << static_cast<int>(edge)));
  }

 private:
  struct Track {
    uint32_t id = 0;
    double anchorX = 0, anchorY = 0;  // where it last came to rest
    double anchorMs = 0;              // since when
    bool palm = false;
    bool resting = false;
    bool fresh = false;  // appeared in this update
    bool seen = false;   // scratch
  };

  double signedTravel(Edge edge, double along) const;
  static double alongOf(Edge edge, const Contact& c) { return runsVertically(edge) ? c.y : c.x; }
  void updateTracks(const std::vector<Contact>& contacts, double nowMs);
  const Track* track(uint32_t id) const;
  bool typedRecently(double nowMs) const;
  bool tracking() const { return state_ == State::Candidate || state_ == State::Active; }

  Settings settings_ = Settings::defaults();
  Tuning tuning_;
  State state_ = State::Idle;
  Edge edge_ = Edge::Left;
  unsigned candidates_ = 0;  // bit per Edge
  uint32_t id_ = 0;
  double startX_ = 0, startY_ = 0;
  double landedMs_ = 0;
  double lastTypingMs_ = -1e18;
  // Active: the filtered and raw position along the edge, and the speed estimate.
  double filtered_ = 0;
  double lastRaw_ = 0;
  double lastMs_ = 0;
  double speed_ = 0;
  std::vector<Track> tracks_;            // every contact down, until it lifts
  std::vector<const Contact*> fingers_;  // scratch, reused every update
};

}  // namespace touchi
