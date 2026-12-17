#include "core/gesture.hpp"

#include <cmath>

namespace touchi {
namespace {
constexpr unsigned bit(Edge e) { return 1u << static_cast<int>(e); }
}  // namespace

bool GestureEngine::inZone(Edge edge, const Contact& c, PadSize pad) const {
  const double zone = settings_.edge(edge).zoneMm;
  switch (edge) {
    case Edge::Left: return c.x <= zone;
    case Edge::Right: return c.x >= pad.width - zone;
    case Edge::Top: return c.y <= zone;
    case Edge::Bottom: return c.y >= pad.height - zone;
  }
  return false;
}

double GestureEngine::signedTravel(Edge edge, double dx, double dy) const {
  // Screen y grows downwards, so sliding up is negative dy.
  double travel = runsVertically(edge) ? -dy : dx;
  return settings_.edge(edge).invert ? -travel : travel;
}

const Contact* GestureEngine::tracked(const std::vector<Contact>& contacts) const {
  for (const Contact& c : contacts)
    if (c.id == id_) return &c;
  return nullptr;
}

EngineResult GestureEngine::update(const std::vector<Contact>& contacts, bool buttonDown,
                                   PadSize pad) {
  EngineResult r;
  switch (state_) {
    case State::Idle: {
      if (contacts.empty()) break;
      state_ = State::Passthrough;
      if (contacts.size() != 1 || buttonDown || !settings_.enabled) break;
      const Contact& c = contacts.front();
      candidates_ = 0;
      for (Edge e : kAllEdges)
        if (settings_.edge(e).action != Action::None && inZone(e, c, pad)) candidates_ |= bit(e);
      if (candidates_ == 0) break;
      state_ = State::Candidate;
      id_ = c.id;
      startX_ = lastX_ = c.x;
      startY_ = lastY_ = c.y;
      break;
    }

    case State::Candidate: {
      const Contact* c = tracked(contacts);
      if (c == nullptr || contacts.size() != 1 || buttonDown) {
        state_ = contacts.empty() ? State::Idle : State::Passthrough;
        r.releasePointer = true;
        break;
      }
      const double dx = c->x - startX_, dy = c->y - startY_;
      if (std::hypot(dx, dy) < tuning_.commitMm) break;

      // In a corner two edges compete: the one the finger slides along wins.
      int best = -1;
      double bestAlong = 0;
      for (Edge e : kAllEdges) {
        if (!(candidates_ & bit(e))) continue;
        const double along = runsVertically(e) ? std::fabs(dy) : std::fabs(dx);
        const double across = runsVertically(e) ? std::fabs(dx) : std::fabs(dy);
        if (along >= tuning_.alongRatio * across && along > bestAlong) {
          best = static_cast<int>(e);
          bestAlong = along;
        }
      }
      if (best < 0) {  // heading into the pad: an ordinary cursor move
        state_ = State::Passthrough;
        r.releasePointer = true;
        break;
      }
      state_ = State::Active;
      edge_ = static_cast<Edge>(best);
      r.events.push_back({GestureEvent::Type::Begin, edge_, 0});
      // The travel spent deciding counts, so the gesture responds at once.
      r.events.push_back({GestureEvent::Type::Move, edge_, signedTravel(edge_, dx, dy)});
      lastX_ = c->x;
      lastY_ = c->y;
      break;
    }

    case State::Active: {
      const Contact* c = tracked(contacts);
      if (c == nullptr || contacts.size() != 1 || buttonDown) {
        r.events.push_back({GestureEvent::Type::End, edge_, 0});
        state_ = contacts.empty() ? State::Idle : State::Passthrough;
        break;
      }
      const double travel = signedTravel(edge_, c->x - lastX_, c->y - lastY_);
      lastX_ = c->x;
      lastY_ = c->y;
      if (travel != 0) r.events.push_back({GestureEvent::Type::Move, edge_, travel});
      break;
    }

    case State::Passthrough:
      if (contacts.empty()) state_ = State::Idle;
      break;
  }
  r.suppressPointer = state_ == State::Candidate || state_ == State::Active;
  return r;
}

EngineResult GestureEngine::reset() {
  EngineResult r;
  if (state_ == State::Active) r.events.push_back({GestureEvent::Type::End, edge_, 0});
  if (state_ == State::Candidate) r.releasePointer = true;
  state_ = State::Idle;
  return r;
}

}  // namespace touchi
