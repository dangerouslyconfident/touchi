#include "core/gesture.hpp"

#include <algorithm>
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

bool GestureEngine::isPalm(const Contact& c) const {
  return c.palm || std::find(palmIds_.begin(), palmIds_.end(), c.id) != palmIds_.end();
}

double GestureEngine::signedTravel(Edge edge, double dx, double dy) const {
  // Screen y grows downwards, so sliding up is negative dy.
  double travel = runsVertically(edge) ? -dy : dx;
  return settings_.edge(edge).invert ? -travel : travel;
}

// Remembers palms until they lift: some touchpads flag a palm only in some
// reports, and a contact that was a palm once shouldn't count as a finger.
void GestureEngine::trackPalms(const std::vector<Contact>& contacts) {
  std::erase_if(palmIds_, [&](uint32_t id) {
    return std::none_of(contacts.begin(), contacts.end(),
                        [id](const Contact& c) { return c.id == id; });
  });
  for (const Contact& c : contacts)
    if (c.palm && std::find(palmIds_.begin(), palmIds_.end(), c.id) == palmIds_.end())
      palmIds_.push_back(c.id);
}

bool GestureEngine::typedRecently(double nowMs) const {
  const double guardMs = settings_.typingGuardSeconds * 1000;
  return guardMs > 0 && nowMs - lastTypingMs_ < guardMs;
}

EngineResult GestureEngine::update(const std::vector<Contact>& contacts, bool buttonDown,
                                   PadSize pad, double nowMs) {
  trackPalms(contacts);
  fingers_.clear();
  for (const Contact& c : contacts)
    if (!isPalm(c)) fingers_.push_back(&c);
  // The finger being followed: nullptr once it has lifted or turned out to be a palm.
  const Contact* tracked = nullptr;
  for (const Contact* c : fingers_)
    if (c->id == id_) tracked = c;
  const bool trackedIsPalm =
      tracked == nullptr && std::any_of(contacts.begin(), contacts.end(),
                                        [this](const Contact& c) { return c.id == id_; });
  const State afterwards = fingers_.empty() ? State::Idle : State::Passthrough;

  EngineResult r;
  switch (state_) {
    case State::Idle: {
      if (fingers_.empty()) break;
      state_ = State::Passthrough;
      if (fingers_.size() != 1 || buttonDown || !settings_.enabled || typedRecently(nowMs)) break;
      const Contact& c = *fingers_.front();
      candidates_ = 0;
      for (Edge e : kAllEdges)
        if (settings_.edge(e).action != Action::None && inZone(e, c, pad)) candidates_ |= bit(e);
      if (candidates_ == 0) break;
      state_ = State::Candidate;
      id_ = c.id;
      startX_ = lastX_ = c.x;
      startY_ = lastY_ = c.y;
      landedMs_ = nowMs;
      break;
    }

    case State::Candidate: {
      if (tracked == nullptr || fingers_.size() != 1 || buttonDown ||
          nowMs - landedMs_ > tuning_.restMs) {
        state_ = afterwards;
        r.releasePointer = true;
        break;
      }
      if (nowMs - landedMs_ < tuning_.settleMs) break;
      const double dx = tracked->x - startX_, dy = tracked->y - startY_;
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
      lastX_ = tracked->x;
      lastY_ = tracked->y;
      break;
    }

    case State::Active: {
      if (trackedIsPalm) {
        r.events.push_back({GestureEvent::Type::Cancel, edge_, 0});
        state_ = afterwards;
        break;
      }
      if (tracked == nullptr || fingers_.size() != 1 || buttonDown) {
        r.events.push_back({GestureEvent::Type::End, edge_, 0});
        state_ = afterwards;
        break;
      }
      const double travel = signedTravel(edge_, tracked->x - lastX_, tracked->y - lastY_);
      lastX_ = tracked->x;
      lastY_ = tracked->y;
      if (travel != 0) r.events.push_back({GestureEvent::Type::Move, edge_, travel});
      break;
    }

    case State::Passthrough:
      if (fingers_.empty()) state_ = State::Idle;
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
  palmIds_.clear();
  return r;
}

}  // namespace touchi
