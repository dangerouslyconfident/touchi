#pragma once

#include <cstdint>
#include <vector>

#include "core/settings.hpp"

namespace touchi {

// One finger on the pad, in millimetres from the pad's top-left corner.
struct Contact {
  uint32_t id = 0;
  double x = 0;
  double y = 0;
};

struct PadSize {
  double width = 0;   // mm
  double height = 0;  // mm
};

struct GestureEvent {
  enum class Type { Begin, Move, End };
  Type type = Type::Begin;
  Edge edge = Edge::Left;
  // Move only: signed travel along the edge since the last event, in mm.
  // Positive means increase / forward (up on the side edges, right on the
  // top and bottom edges, swapped when the edge is inverted).
  double travelMm = 0;
};

struct EngineResult {
  std::vector<GestureEvent> events;
  bool suppressPointer = false;  // a finger is on an edge: hold the cursor still
  bool releasePointer = false;   // it was not an edge gesture: give back the held cursor motion
};

// Turns touchpad frames into edge gestures. Platform-independent: after each
// touchpad report, pass the fingers that are down.
//
// A single finger that lands inside an edge zone becomes a candidate. Once it
// has moved commitMm, it either commits to the edge it is sliding along or, if
// it is heading anywhere else, is handed back to the normal cursor. Any second
// finger, a click, or lifting the finger ends things.
class GestureEngine {
 public:
  enum class State { Idle, Candidate, Active, Passthrough };

  struct Tuning {
    double commitMm = 3.0;    // travel needed before deciding
    double alongRatio = 1.3;  // travel along the edge must beat travel across it by this factor
  };

  void setSettings(const Settings& settings) { settings_ = settings; }
  void setTuning(const Tuning& tuning) { tuning_ = tuning; }
  const Settings& settings() const { return settings_; }

  // contacts: fingers touching the pad now, with palms and lifted fingers left out.
  EngineResult update(const std::vector<Contact>& contacts, bool buttonDown, PadSize pad);
  // Ends whatever is in progress, e.g. when the touchpad goes away.
  EngineResult reset();

  State state() const { return state_; }
  Edge activeEdge() const { return edge_; }
  bool inZone(Edge edge, const Contact& c, PadSize pad) const;

 private:
  double signedTravel(Edge edge, double dx, double dy) const;
  const Contact* tracked(const std::vector<Contact>& contacts) const;

  Settings settings_ = Settings::defaults();
  Tuning tuning_;
  State state_ = State::Idle;
  Edge edge_ = Edge::Left;
  unsigned candidates_ = 0;  // bit per Edge
  uint32_t id_ = 0;
  double startX_ = 0, startY_ = 0;
  double lastX_ = 0, lastY_ = 0;
};

}  // namespace touchi
