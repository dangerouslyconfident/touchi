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

const GestureEngine::Track* GestureEngine::track(uint32_t id) const {
  for (const Track& t : tracks_)
    if (t.id == id) return &t;
  return nullptr;
}

bool GestureEngine::isPalm(const Contact& c) const {
  if (c.palm) return true;
  const Track* t = track(c.id);
  return t && t->palm;
}

bool GestureEngine::isResting(const Contact& c) const {
  const Track* t = track(c.id);
  return t && t->resting;
}

double GestureEngine::signedTravel(Edge edge, double along) const {
  // Screen y grows downwards, so sliding up is negative.
  const double travel = runsVertically(edge) ? -along : along;
  return settings_.edge(edge).invert ? -travel : travel;
}

// Follows every contact from landing to lifting: palms stay palms until they
// lift (some touchpads flag a palm only in some reports), and contacts that
// stay put become resting.
void GestureEngine::updateTracks(const std::vector<Contact>& contacts, double nowMs) {
  for (Track& t : tracks_) {
    t.seen = false;
    t.fresh = false;
  }
  for (const Contact& c : contacts) {
    Track* t = nullptr;
    for (Track& existing : tracks_)
      if (existing.id == c.id) t = &existing;
    if (!t) {
      tracks_.push_back({c.id, c.x, c.y, nowMs, false, false, true, false});
      t = &tracks_.back();
    }
    t->seen = true;
    if (c.palm || (tuning_.palmSizeMm > 0 && c.sizeMm >= tuning_.palmSizeMm)) t->palm = true;

    const double moved = std::hypot(c.x - t->anchorX, c.y - t->anchorY);
    if (t->resting) {
      if (moved > std::min(tuning_.wakeMm, tuning_.commitMm * 0.75)) {
        t->resting = false;
        t->anchorX = c.x;
        t->anchorY = c.y;
        t->anchorMs = nowMs;
      }
    } else if (moved > tuning_.restingMoveMm) {
      t->anchorX = c.x;
      t->anchorY = c.y;
      t->anchorMs = nowMs;
    } else if (nowMs - t->anchorMs >= tuning_.restingMs && !(tracking() && c.id == id_)) {
      // The finger being followed never rests: Candidate has its own rule for that.
      t->resting = true;
    }
  }
  std::erase_if(tracks_, [](const Track& t) { return !t.seen; });
}

bool GestureEngine::typedRecently(double nowMs) const {
  const double guardMs = settings_.typingGuardSeconds * 1000;
  return guardMs > 0 && nowMs - lastTypingMs_ < guardMs;
}

EngineResult GestureEngine::update(const std::vector<Contact>& contacts, bool buttonDown,
                                   PadSize pad, double nowMs) {
  updateTracks(contacts, nowMs);
  fingers_.clear();
  for (const Contact& c : contacts)
    if (!isPalm(c) && !isResting(c)) fingers_.push_back(&c);
  // The finger being followed: nullptr once it has lifted or turned out to be a palm.
  const Contact* tracked = nullptr;
  for (const Contact* c : fingers_)
    if (c->id == id_) tracked = c;
  bool trackedIsPalm = false;
  if (tracked == nullptr)
    for (const Contact& c : contacts)
      if (c.id == id_ && isPalm(c)) trackedIsPalm = true;
  const State afterwards = fingers_.empty() ? State::Idle : State::Passthrough;

  EngineResult r;
  switch (state_) {
    case State::Idle: {
      if (fingers_.empty()) break;
      state_ = State::Passthrough;
      if (fingers_.size() != 1 || buttonDown || !settings_.enabled || typedRecently(nowMs)) break;
      const Contact& c = *fingers_.front();
      // Only a touch that has just landed: a resting thumb that starts moving isn't a swipe.
      const Track* t = track(c.id);
      if (!t || !t->fresh) break;
      candidates_ = 0;
      for (Edge e : kAllEdges)
        if (settings_.edge(e).action != Action::None && inZone(e, c, pad)) candidates_ |= bit(e);
      if (candidates_ == 0) break;
      state_ = State::Candidate;
      r.candidateStarted = true;
      id_ = c.id;
      startX_ = c.x;
      startY_ = c.y;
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
      const double raw = alongOf(edge_, *tracked);
      const double moved = runsVertically(edge_) ? dy : dx;
      // The dead band starts taken up in the direction the finger is going,
      // so carrying on responds at once and only a reversal meets it.
      filtered_ = raw - (moved > 0 ? 1 : -1) * tuning_.jitterMm;
      lastRaw_ = raw;
      lastMs_ = nowMs;
      speed_ = std::fabs(moved) / std::max(nowMs - landedMs_, 1.0) * 1000;
      r.events.push_back({GestureEvent::Type::Begin, edge_, 0, 0});
      // The travel spent deciding counts, so the gesture responds at once.
      r.events.push_back({GestureEvent::Type::Move, edge_, signedTravel(edge_, moved), speed_});
      break;
    }

    case State::Active: {
      if (trackedIsPalm) {
        r.events.push_back({GestureEvent::Type::Cancel, edge_, 0, 0});
        state_ = afterwards;
        break;
      }
      if (tracked == nullptr || fingers_.size() != 1 || buttonDown) {
        r.events.push_back({GestureEvent::Type::End, edge_, 0, 0});
        state_ = afterwards;
        break;
      }
      const double raw = alongOf(edge_, *tracked);
      const double dt = nowMs - lastMs_;
      if (dt > 0) {
        const double instant = std::fabs(raw - lastRaw_) / dt * 1000;
        speed_ += (1 - std::exp(-dt / tuning_.speedTauMs)) * (instant - speed_);
        lastMs_ = nowMs;
      }
      lastRaw_ = raw;
      double next = filtered_;
      if (raw - next > tuning_.jitterMm) next = raw - tuning_.jitterMm;
      else if (next - raw > tuning_.jitterMm) next = raw + tuning_.jitterMm;
      const double delta = next - filtered_;
      filtered_ = next;
      if (delta != 0)
        r.events.push_back({GestureEvent::Type::Move, edge_, signedTravel(edge_, delta), speed_});
      break;
    }

    case State::Passthrough:
      if (fingers_.empty()) state_ = State::Idle;
      break;
  }
  r.suppressPointer = tracking();
  return r;
}

EngineResult GestureEngine::reset() {
  EngineResult r;
  if (state_ == State::Active) r.events.push_back({GestureEvent::Type::End, edge_, 0, 0});
  if (state_ == State::Candidate) r.releasePointer = true;
  state_ = State::Idle;
  tracks_.clear();
  return r;
}

}  // namespace touchi
