// Tests for the platform-independent code: gesture engine, gesture actions,
// settings parser and the Linux multitouch parser.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "core/gesture.hpp"
#include "core/gesture_actions.hpp"
#include "core/mt_parser.hpp"
#include "core/scroll_coaster.hpp"
#include "core/settings.hpp"

using namespace touchi;

namespace {

int failures = 0;

void check(bool ok, const char* what, int line) {
  if (!ok) {
    std::printf("  FAIL (line %d): %s\n", line, what);
    ++failures;
  }
}
#define CHECK(x) check((x), #x, __LINE__)

constexpr PadSize kPad{120, 75};

// Drives the engine with one finger and records what comes out. Each frame is
// 8 ms after the last, like a touchpad reporting at 125 Hz.
struct Driver {
  GestureEngine engine;
  std::vector<GestureEvent> events;
  bool suppress = false;
  bool released = false;
  double now = 1000;

  explicit Driver(const Settings& s = Settings::defaults()) { engine.setSettings(s); }

  void frame(std::vector<Contact> contacts, bool button = false) {
    now += 8;
    EngineResult r = engine.update(contacts, button, kPad, now);
    events.insert(events.end(), r.events.begin(), r.events.end());
    suppress = r.suppressPointer;
    released = released || r.releasePointer;
  }
  // Slides finger `id` from (x0,y0) to (x1,y1) in small steps.
  void slide(double x0, double y0, double x1, double y1, uint32_t id = 1, int steps = 20) {
    for (int i = 0; i <= steps; ++i) {
      double t = static_cast<double>(i) / steps;
      frame({{id, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t}});
    }
  }
  void lift() { frame({}); }

  int count(GestureEvent::Type type) const {
    int n = 0;
    for (const GestureEvent& e : events) n += e.type == type;
    return n;
  }
  double travel() const {
    double sum = 0;
    for (const GestureEvent& e : events)
      if (e.type == GestureEvent::Type::Move) sum += e.travelMm;
    return sum;
  }
  bool allOnEdge(Edge edge) const {
    for (const GestureEvent& e : events)
      if (e.edge != edge) return false;
    return true;
  }
};

void testRightEdgeSwipeUp() {
  Driver d;
  d.slide(117, 60, 117, 20);
  CHECK(d.suppress);
  CHECK(d.engine.state() == GestureEngine::State::Active);
  d.lift();
  CHECK(d.count(GestureEvent::Type::Begin) == 1);
  CHECK(d.count(GestureEvent::Type::End) == 1);
  CHECK(d.allOnEdge(Edge::Right));
  CHECK(std::fabs(d.travel() - 40) < 1e-6);  // all 40 mm, including the part spent deciding
  CHECK(!d.suppress);
  CHECK(!d.released);
  CHECK(d.engine.state() == GestureEngine::State::Idle);
}

void testLeftEdgeSwipeDownIsNegative() {
  Driver d;
  d.slide(3, 10, 3, 50);
  d.lift();
  CHECK(d.allOnEdge(Edge::Left));
  CHECK(std::fabs(d.travel() + 40) < 1e-6);
}

void testInvert() {
  Settings s = Settings::defaults();
  s.edge(Edge::Left).invert = true;
  Driver d(s);
  d.slide(3, 10, 3, 50);
  CHECK(std::fabs(d.travel() - 40) < 1e-6);
}

void testTopEdgeSwipeRight() {
  Driver d;
  d.slide(30, 2, 90, 2);
  d.lift();
  CHECK(d.allOnEdge(Edge::Top));
  CHECK(std::fabs(d.travel() - 60) < 1e-6);
}

void testMovingInwardIsNormalCursor() {
  Driver d;
  d.slide(3, 40, 40, 40);  // starts on the left edge, heads into the pad
  CHECK(d.events.empty());
  CHECK(d.released);  // held-back cursor motion is given back
  CHECK(!d.suppress);
  CHECK(d.engine.state() == GestureEngine::State::Passthrough);
  d.lift();
  CHECK(d.engine.state() == GestureEngine::State::Idle);
}

void testDiagonalFromEdgeIsNormalCursor() {
  Driver d;
  d.slide(3, 40, 13, 30);  // 45 degrees: neither along nor across wins clearly
  CHECK(d.events.empty());
  CHECK(d.released);
}

void testMiddleOfPadIgnored() {
  Driver d;
  d.slide(60, 40, 60, 10);
  CHECK(d.events.empty());
  CHECK(!d.suppress);
  CHECK(!d.released);
  CHECK(d.engine.state() == GestureEngine::State::Passthrough);
}

void testCornerPicksDirection() {
  Driver a;
  a.slide(2, 2, 40, 2);  // top-left corner, sliding right: top edge
  CHECK(a.count(GestureEvent::Type::Begin) == 1 && a.allOnEdge(Edge::Top));
  Driver b;
  b.slide(2, 2, 2, 40);  // top-left corner, sliding down: left edge
  CHECK(b.count(GestureEvent::Type::Begin) == 1 && b.allOnEdge(Edge::Left));
}

void testUnassignedEdgeIgnored() {
  Driver d;  // the bottom edge does nothing by default
  d.slide(30, 73, 90, 73);
  CHECK(d.events.empty());
  CHECK(!d.suppress);
}

void testDisabled() {
  Settings s = Settings::defaults();
  s.enabled = false;
  Driver d(s);
  d.slide(117, 60, 117, 20);
  CHECK(d.events.empty());
  CHECK(!d.suppress);
}

void testSecondFingerDuringCandidateReleases() {
  Driver d;
  d.frame({{1, 117, 40}});
  CHECK(d.suppress);
  d.frame({{1, 117, 40}, {2, 60, 40}});
  CHECK(!d.suppress);
  CHECK(d.released);
  CHECK(d.events.empty());
}

void testSecondFingerDuringActiveEnds() {
  Driver d;
  d.slide(117, 60, 117, 30);
  d.frame({{1, 117, 30}, {2, 60, 40}});
  CHECK(d.count(GestureEvent::Type::End) == 1);
  CHECK(!d.suppress);
  CHECK(!d.released);  // motion during a real gesture is dropped, not replayed
  d.frame({{2, 60, 40}});
  CHECK(d.engine.state() == GestureEngine::State::Passthrough);  // waits for every finger to lift
}

void testClickDuringCandidateReleases() {
  Driver d;
  d.frame({{1, 117, 40}});
  d.frame({{1, 117, 40}}, /*button=*/true);
  CHECK(d.released);
  CHECK(!d.suppress);
}

void testTapInZone() {
  Driver d;
  d.frame({{1, 117, 40}});
  d.lift();
  CHECK(d.events.empty());
  CHECK(d.engine.state() == GestureEngine::State::Idle);
}

void testRestingFingerLetsGo() {
  Driver d;
  for (int i = 0; i < 50; ++i) d.frame({{1, 117 + (i % 2) * 0.3, 40}});  // 400 ms
  CHECK(d.engine.state() == GestureEngine::State::Candidate);
  CHECK(d.suppress);
  for (int i = 0; i < 40; ++i) d.frame({{1, 117, 40}});  // past 600 ms: it's resting
  CHECK(d.engine.isResting({1, 117, 40}));  // and no longer counts as a finger at all
  CHECK(d.engine.state() == GestureEngine::State::Idle);
  CHECK(!d.suppress);
  CHECK(d.released);
  d.slide(117, 40, 117, 10);  // sliding now is too late: still the same touch
  CHECK(d.events.empty());
}

void testWaitsToSettleBeforeDeciding() {
  Driver d;
  d.frame({{1, 117, 50}});
  d.frame({{1, 117, 44}});  // 6 mm along the edge in 8 ms: too soon to tell
  CHECK(d.engine.state() == GestureEngine::State::Candidate);
  CHECK(d.events.empty());
  for (int i = 0; i < 8; ++i) d.frame({{1, 117, 44 - i * 0.5}});
  CHECK(d.engine.state() == GestureEngine::State::Active);
  CHECK(d.count(GestureEvent::Type::Begin) == 1);
  CHECK(std::fabs(d.travel() - 9.5) < 1e-6);  // nothing lost while it settled
}

void testFlaggedPalmIgnored() {
  Driver d;
  for (int i = 0; i <= 20; ++i) d.frame({{1, 117, 60.0 - i * 2, true}});
  CHECK(d.events.empty());
  CHECK(!d.suppress);
  CHECK(d.engine.state() == GestureEngine::State::Idle);  // a palm alone is nothing
}

void testPalmElsewhereDoesntBlockFinger() {
  Driver d;
  Contact palm{9, 20, 70, true};  // heel of the hand resting at the bottom left
  for (int i = 0; i <= 20; ++i) d.frame({palm, {1, 117, 60.0 - i * 2}});
  CHECK(d.count(GestureEvent::Type::Begin) == 1);
  CHECK(d.allOnEdge(Edge::Right));
}

void testPalmFlaggedLateCancels() {
  Driver d;
  d.slide(117, 60, 117, 40);
  CHECK(d.engine.state() == GestureEngine::State::Active);
  d.frame({{1, 117, 38, true}});  // the touchpad now says it was a palm
  CHECK(d.count(GestureEvent::Type::Cancel) == 1);
  CHECK(d.count(GestureEvent::Type::End) == 0);
  CHECK(!d.suppress);
  d.frame({{1, 117, 30, false}});  // the flag drops again: still a palm until it lifts
  CHECK(d.count(GestureEvent::Type::Begin) == 1);
  CHECK(d.engine.state() == GestureEngine::State::Idle);
  d.lift();
  d.slide(117, 60, 117, 40);  // a new touch with the same id is a finger again
  CHECK(d.count(GestureEvent::Type::Begin) == 2);
}

void testPalmDuringCandidateReleases() {
  Driver d;
  d.frame({{1, 117, 40}});
  CHECK(d.suppress);
  d.frame({{1, 117, 40, true}});
  CHECK(!d.suppress);
  CHECK(d.released);
  CHECK(d.events.empty());
}

void testTypingGuard() {
  Driver d;
  d.engine.noteTyping(d.now);
  d.now += 300;  // 0.3 s later: inside the default 0.5 s
  d.slide(117, 60, 117, 20);
  CHECK(d.events.empty());
  CHECK(!d.suppress);
  d.lift();
  d.now += 300;
  d.slide(117, 60, 117, 20);  // 0.6 s+ after typing: works
  CHECK(d.count(GestureEvent::Type::Begin) == 1);

  Settings off = Settings::defaults();
  off.typingGuardSeconds = 0;
  Driver e(off);
  e.engine.noteTyping(e.now);
  e.slide(117, 60, 117, 20);
  CHECK(e.count(GestureEvent::Type::Begin) == 1);
}

void testJitterDoesntNudgeTheLevel() {
  Driver d;
  d.slide(117, 60, 117, 40);
  CHECK(d.engine.state() == GestureEngine::State::Active);
  const size_t before = d.events.size();
  for (int i = 0; i < 30; ++i) d.frame({{1, 117 + 0.1 * (i % 3), 40 + 0.2 * (i % 2)}});
  CHECK(d.events.size() == before);  // a finger holding still, as the sensor sees it
  d.slide(117, 40, 117, 45, 1, 10);  // a real move back down
  CHECK(d.events.size() > before);
  CHECK(std::fabs(d.travel() - (20 - 5 + 2 * 0.25)) < 1e-6);  // the dead band, once
  d.lift();
  CHECK(d.count(GestureEvent::Type::End) == 1);
}

void testSpeedIsMeasured() {
  Driver d;
  d.slide(117, 70, 117, 10, 1, 30);  // 60 mm in 240 ms: 250 mm/s
  double speed = 0;
  for (const GestureEvent& e : d.events)
    if (e.type == GestureEvent::Type::Move) speed = e.speedMmS;
  CHECK(speed > 200 && speed < 300);
  Driver slow;
  slow.slide(117, 60, 117, 50, 1, 60);  // 10 mm in 480 ms: about 21 mm/s
  for (const GestureEvent& e : slow.events)
    if (e.type == GestureEvent::Type::Move) speed = e.speedMmS;
  CHECK(speed > 12 && speed < 32);
}

void testRestingThumbDoesntBlockASwipe() {
  Driver d;
  const Contact thumb{7, 60, 72};
  for (int i = 0; i < 60; ++i) d.frame({thumb});  // parked for 480 ms
  CHECK(d.engine.isResting(thumb));
  CHECK(d.engine.state() == GestureEngine::State::Idle);
  for (int i = 0; i <= 20; ++i) d.frame({thumb, {1, 117, 60.0 - i * 2}});
  CHECK(d.count(GestureEvent::Type::Begin) == 1);
  CHECK(d.allOnEdge(Edge::Right));
  // The thumb moves off: now there are two fingers, so the swipe ends.
  d.frame({{7, 66, 70}, {1, 117, 18}});
  CHECK(d.count(GestureEvent::Type::End) == 1);
}

// One finger pauses, then a second lands on an edge and both scroll together:
// that's a two-finger scroll, not a swipe. The paused finger has to count
// again as soon as it moves, before the other could commit.
void testTwoFingerScrollAfterAPause() {
  for (double step : {0.1, 0.5, 1.5}) {  // slow, medium and quick scrolls, mm per frame
    Driver d;
    for (int i = 0; i < 65; ++i) d.frame({{7, 60, 50}});  // 520 ms still: resting
    CHECK(d.engine.isResting({7, 60, 50}));
    for (int i = 1; i <= 40; ++i) d.frame({{7, 60, 50 - i * step}, {1, 117, 50 - i * step}});
    CHECK(d.events.empty());
    CHECK(d.engine.state() != GestureEngine::State::Active);
  }
}

void testFreshThumbStillBlocks() {
  Driver d;
  const Contact thumb{7, 60, 72};
  for (int i = 0; i < 10; ++i) d.frame({thumb});  // only 80 ms: could be a second finger
  for (int i = 0; i <= 20; ++i) d.frame({thumb, {1, 117, 60.0 - i * 2}});
  CHECK(d.events.empty());
}

void testWokenRestingTouchDoesntSwipe() {
  Settings s = Settings::defaults();
  s.edge(Edge::Bottom).action = Action::Tabs;
  Driver d(s);
  for (int i = 0; i < 100; ++i) d.frame({{3, 40, 73}});  // a thumb on the bottom strip
  d.slide(40, 73, 100, 73, 3);  // then slides along it: not a swipe, it never just landed
  CHECK(d.events.empty());
}

void testBigContactIsAPalm() {
  Driver d;
  for (int i = 0; i <= 20; ++i) d.frame({{1, 117, 60.0 - i * 2, false, 32}});
  CHECK(d.events.empty());
  CHECK(!d.suppress);
  Driver finger;
  for (int i = 0; i <= 20; ++i) finger.frame({{1, 117, 60.0 - i * 2, false, 9}});
  CHECK(finger.count(GestureEvent::Type::Begin) == 1);
  Driver flattens;  // a finger that becomes a palm halfway
  for (int i = 0; i <= 20; ++i) flattens.frame({{1, 117, 60.0 - i * 2, false, i < 12 ? 9.0 : 30.0}});
  CHECK(flattens.count(GestureEvent::Type::Cancel) == 1);
}

void testCandidateStartedOnce() {
  GestureEngine engine;
  engine.setSettings(Settings::defaults());
  int started = 0;
  double now = 0;
  for (int i = 0; i < 10; ++i) {
    now += 8;
    started += engine.update({{1, 117, 40.0 - i}}, false, kPad, now).candidateStarted;
  }
  CHECK(started == 1);
}

void testSetEdgesSwitchesProfile() {
  Driver d;
  EdgeSet edges = Settings::defaults().edges;
  edges[static_cast<int>(Edge::Right)].action = Action::None;
  d.engine.setEdges(edges);
  d.slide(117, 60, 117, 20);
  CHECK(d.events.empty());
  CHECK(d.engine.settings().typingGuardSeconds == 0.5);  // the rest stays
}

// Throws random touches at the engine and checks it never loses track:
// gestures open and close in pairs, the pointer is never held with nothing on
// the pad, and the commands stay balanced.
void testRandomTouchesStayConsistent() {
  uint64_t seed = 0x9E3779B97F4A7C15ull;
  auto next = [&] {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
  };
  auto uniform = [&](double lo, double hi) { return lo + (hi - lo) * (next() % 100000) / 1e5; };
  bool paired = true, held = true, idle = true, finite = true, levels = true, steps = true;
  for (int run = 0; run < 400; ++run) {
    Settings s = Settings::defaults();
    for (Edge e : kAllEdges) {
      s.edge(e).action = static_cast<Action>(next() % kActionCount);
      s.edge(e).invert = next() % 2;
      s.edge(e).speedSensitive = next() % 2;
      s.edge(e).zoneMm = uniform(kMinZoneMm, kMaxZoneMm);
    }
    s.typingGuardSeconds = next() % 3 == 0 ? 0.5 : 0;
    GestureEngine engine;
    engine.setSettings(s);
    GestureActions actions;
    std::vector<Contact> contacts;
    uint32_t nextId = 1;
    double now = 0;
    bool open = false, levelOpen = false;
    for (int f = 0; f < 300; ++f) {
      now += uniform(3, 20);
      if (next() % 9 == 0) engine.noteTyping(now);
      if (contacts.size() < 3 && next() % 12 == 0) {  // lands, often near an edge
        Contact c{nextId++, uniform(0, kPad.width), uniform(0, kPad.height)};
        if (next() % 2) c.x = next() % 2 ? uniform(0, 6) : kPad.width - uniform(0, 6);
        contacts.push_back(c);
      }
      if (!contacts.empty() && next() % 25 == 0) contacts.erase(contacts.begin() + next() % contacts.size());
      for (Contact& c : contacts) {
        const double step = next() % 4 == 0 ? 0 : uniform(0, 3);
        c.x = std::clamp(c.x + (next() % 3 == 0 ? uniform(-step, step) : 0), 0.0, kPad.width);
        c.y = std::clamp(c.y + uniform(-step, step), 0.0, kPad.height);
        if (next() % 60 == 0) c.palm = !c.palm;
        if (next() % 80 == 0) c.sizeMm = uniform(5, 40);
      }
      const bool button = next() % 40 == 0;
      const EngineResult r = engine.update(contacts, button, kPad, now);
      for (const GestureEvent& e : r.events) {
        switch (e.type) {
          case GestureEvent::Type::Begin: paired &= !open; open = true; break;
          case GestureEvent::Type::Move:
            paired &= open;
            finite &= std::isfinite(e.travelMm) && std::isfinite(e.speedMmS) && e.speedMmS >= 0;
            break;
          case GestureEvent::Type::End:
          case GestureEvent::Type::Cancel: paired &= open; open = false; break;
        }
        ActionCommand c;
        if (!actions.onEvent(e, s, kPad, c)) continue;
        switch (c.kind) {
          case ActionCommand::Kind::BeginLevel: levels &= !levelOpen; levelOpen = true; break;
          case ActionCommand::Kind::Level: levels &= levelOpen && std::isfinite(c.change); break;
          case ActionCommand::Kind::EndLevel:
          case ActionCommand::Kind::CancelLevel: levels &= levelOpen; levelOpen = false; break;
          case ActionCommand::Kind::Step: steps &= c.steps != 0; break;
          case ActionCommand::Kind::Scroll: finite &= std::isfinite(c.change); break;
          case ActionCommand::Kind::Finish: levels &= !levelOpen; break;
        }
      }
      const auto state = engine.state();
      held &= r.suppressPointer ==
              (state == GestureEngine::State::Candidate || state == GestureEngine::State::Active);
      if (contacts.empty()) idle &= state == GestureEngine::State::Idle && !open && !r.suppressPointer;
    }
  }
  CHECK(paired);
  CHECK(held);
  CHECK(idle);
  CHECK(finite);
  CHECK(levels);
  CHECK(steps);
}

void testGestureActionsContinuous() {
  Settings s = Settings::defaults();  // right edge: volume, 100% per full swipe
  GestureActions actions;
  ActionCommand c;
  CHECK(actions.onEvent({GestureEvent::Type::Begin, Edge::Right, 0}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::BeginLevel && c.action == Action::Volume);
  const uint64_t id = c.gesture;
  CHECK(actions.onEvent({GestureEvent::Type::Move, Edge::Right, 15}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::Level && c.gesture == id);
  CHECK(std::fabs(c.change - 0.2) < 1e-9);  // 15 of 75 mm
  CHECK(actions.onEvent({GestureEvent::Type::Move, Edge::Right, -7.5}, s, kPad, c));
  CHECK(std::fabs(c.change - 0.1) < 1e-9);  // total, not the difference
  CHECK(actions.onEvent({GestureEvent::Type::Cancel, Edge::Right, 0}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::CancelLevel && c.gesture == id);
  CHECK(!actions.onEvent({GestureEvent::Type::Move, Edge::Right, 5}, s, kPad, c));  // over
}

void testGestureActionsStepped() {
  Settings s = Settings::defaults();  // top edge: seek, 6 mm per step
  GestureActions actions;
  ActionCommand c;
  CHECK(!actions.onEvent({GestureEvent::Type::Begin, Edge::Top, 0}, s, kPad, c));
  CHECK(!actions.onEvent({GestureEvent::Type::Move, Edge::Top, 5}, s, kPad, c));
  CHECK(actions.onEvent({GestureEvent::Type::Move, Edge::Top, 8}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::Step && c.steps == 2 && c.net == 2);  // 13 mm
  CHECK(actions.onEvent({GestureEvent::Type::Move, Edge::Top, -14}, s, kPad, c));
  CHECK(c.steps == -2 && c.net == 0);  // back to -1 mm: two steps back
  CHECK(actions.onEvent({GestureEvent::Type::End, Edge::Top, 0}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::Finish && !c.cancelled && c.action == Action::Seek);
  CHECK(!actions.onEvent({GestureEvent::Type::Move, Edge::Top, 8}, s, kPad, c));  // over
}

void testGestureActionsScroll() {
  Settings s = Settings::defaults();
  s.edge(Edge::Right).action = Action::Scroll;
  s.edge(Edge::Right).stepMm = 5;
  GestureActions actions;
  ActionCommand c;
  CHECK(!actions.onEvent({GestureEvent::Type::Begin, Edge::Right, 0}, s, kPad, c));
  CHECK(actions.onEvent({GestureEvent::Type::Move, Edge::Right, 7.5}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::Scroll && std::fabs(c.change - 1.5) < 1e-9);
  CHECK(actions.onEvent({GestureEvent::Type::Move, Edge::Right, -1}, s, kPad, c));
  CHECK(std::fabs(c.change + 0.2) < 1e-9);  // each move on its own, fractions and all
  CHECK(actions.onEvent({GestureEvent::Type::Cancel, Edge::Right, 0}, s, kPad, c));
  CHECK(c.kind == ActionCommand::Kind::Finish && c.cancelled);
}

void testSpeedGain() {
  CHECK(std::fabs(speedGain(120) - 1) < 1e-9);
  CHECK(speedGain(20) < 0.5);
  CHECK(speedGain(400) > 2);
  CHECK(speedGain(0) > 0.3);       // never stops a slow slide altogether
  CHECK(speedGain(1e6) <= 3.0);    // nor runs away on a glitch
  for (double v = 0; v < 600; v += 10) CHECK(speedGain(v + 10) >= speedGain(v));

  Settings s = Settings::defaults();
  s.edge(Edge::Right).speedSensitive = true;
  GestureActions slow, fast;
  ActionCommand a, b;
  slow.onEvent({GestureEvent::Type::Begin, Edge::Right, 0}, s, kPad, a);
  fast.onEvent({GestureEvent::Type::Begin, Edge::Right, 0}, s, kPad, b);
  slow.onEvent({GestureEvent::Type::Move, Edge::Right, 15, 30}, s, kPad, a);
  fast.onEvent({GestureEvent::Type::Move, Edge::Right, 15, 300}, s, kPad, b);
  CHECK(a.change > 0 && a.change < 0.2 * 0.6);  // 15 mm is 20% without the curve
  CHECK(b.change > 0.2 * 1.8);
}

void testMtParser() {
  using namespace evdev;
  MtParser p;
  p.configure({0, 1200, 12}, {0, 800, 12}, 5);  // 100 x 66.7 mm
  CHECK(p.sizeMeasured());
  CHECK(std::fabs(p.size().width - 100) < 1e-9);
  // A finger lands in slot 0.
  p.feed(kEvAbs, kAbsMtSlot, 0);
  p.feed(kEvAbs, kAbsMtTrackingId, 42);
  p.feed(kEvAbs, kAbsMtPositionX, 1140);
  p.feed(kEvAbs, kAbsMtPositionY, 400);
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(p.contacts().size() == 1);
  CHECK(p.contacts()[0].id == 42);
  CHECK(std::fabs(p.contacts()[0].x - 95) < 1e-9);
  CHECK(!p.contacts()[0].palm);
  // A palm lands in slot 1 while the finger moves; then the button goes down.
  p.feed(kEvAbs, kAbsMtPositionY, 380);  // still slot 0
  p.feed(kEvAbs, kAbsMtSlot, 1);
  p.feed(kEvAbs, kAbsMtTrackingId, 43);
  p.feed(kEvAbs, kAbsMtToolType, kMtToolPalm);
  p.feed(kEvAbs, kAbsMtPositionX, 100);
  p.feed(kEvAbs, kAbsMtPositionY, 700);
  p.feed(kEvKey, kBtnLeft, 1);
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(p.contacts().size() == 2);
  CHECK(std::fabs(p.contacts()[0].y - 380 / 12.0) < 1e-9);
  CHECK(p.contacts()[1].palm);
  CHECK(p.button());
  // Both lift.
  p.feed(kEvAbs, kAbsMtTrackingId, -1);
  p.feed(kEvAbs, kAbsMtSlot, 0);
  p.feed(kEvAbs, kAbsMtTrackingId, -1);
  p.feed(kEvKey, kBtnLeft, 0);
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(p.contacts().empty());
  CHECK(!p.button());
  // Lost events: the rest of that frame is skipped and a resync is asked for.
  p.feed(kEvAbs, kAbsMtTrackingId, 50);
  p.feed(kEvSyn, kSynDropped, 0);
  p.feed(kEvAbs, kAbsMtPositionX, 600);
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(p.needsResync());
  p.setSlot(0, 50, 600, 400, false);
  p.feed(kEvAbs, kAbsMtPositionX, 610);
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(!p.needsResync());
  CHECK(p.contacts().size() == 1 && p.contacts()[0].id == 50);

  MtParser guess;  // no resolution: a typical width, square units
  guess.configure({0, 3000, 0}, {0, 2000, 0}, 5);
  CHECK(!guess.sizeMeasured());
  CHECK(std::fabs(guess.size().width - 105) < 1e-9 && std::fabs(guess.size().height - 70) < 1e-9);
}

void testZoneWidth() {
  Settings s = Settings::defaults();
  s.edge(Edge::Right).zoneMm = 4;
  Driver d(s);
  d.slide(114, 60, 114, 20);  // 6 mm in from the right: outside a 4 mm zone
  CHECK(d.events.empty());
}

void testSettingsRoundTrip() {
  Settings s = Settings::defaults();
  s.enabled = false;
  s.theme = Appearance::Dark;
  s.runAsAdmin = true;
  s.typingGuardSeconds = 1.25;
  s.popup.show = false;
  s.popup.style = PopupStyle::Vertical;
  s.popup.position = PopupPosition::TopRight;
  s.popup.followEdge = true;
  s.popup.sizePercent = 125;
  s.popup.opacityPercent = 80;
  s.popup.hideAfterSeconds = 2.5;
  s.popup.theme = Appearance::Light;
  s.popup.systemAccent = false;
  s.popup.accent = 0x3A7BD5;
  s.popup.showValue = false;
  s.edge(Edge::Bottom) = {Action::Keys, 5.5, 150, 12, true, "Ctrl+Shift+Tab", "Alt+Left"};
  Settings back = parseSettings(serializeSettings(s));
  CHECK(!back.enabled);
  CHECK(back.theme == Appearance::Dark);
  CHECK(back.runAsAdmin);
  CHECK(back.typingGuardSeconds == 1.25);
  const PopupSettings& p = back.popup;
  CHECK(!p.show);
  CHECK(p.style == PopupStyle::Vertical);
  CHECK(p.position == PopupPosition::TopRight);
  CHECK(p.followEdge);
  CHECK(p.sizePercent == 125);
  CHECK(p.opacityPercent == 80);
  CHECK(p.hideAfterSeconds == 2.5);
  CHECK(p.theme == Appearance::Light);
  CHECK(!p.systemAccent);
  CHECK(p.accent == 0x3A7BD5);
  CHECK(!p.showValue);
  const EdgeSettings& e = back.edge(Edge::Bottom);
  CHECK(e.action == Action::Keys);
  CHECK(e.zoneMm == 5.5);
  CHECK(e.fullSwipePercent == 150);
  CHECK(e.stepMm == 12);
  CHECK(e.invert);
  CHECK(e.keyForward == "Ctrl+Shift+Tab");
  CHECK(e.keyBackward == "Alt+Left");
  CHECK(back.edge(Edge::Left).action == Action::Brightness);
}

void testSettingsParsingIsForgiving() {
  Settings s = parseSettings(
      "garbage line\n"
      "[LEFT]\r\n"
      "action = Volume\r\n"
      "zone_mm = 999\n"
      "step_mm = abc\n"
      "[nonsense]\n"
      "action = zoom\n"
      "[right]\n"
      "action = not-an-action\n");
  CHECK(s.edge(Edge::Left).action == Action::Volume);
  CHECK(s.edge(Edge::Left).zoneMm == kMaxZoneMm);  // clamped
  CHECK(s.edge(Edge::Left).stepMm == 6);           // bad value ignored
  CHECK(s.edge(Edge::Right).action == Action::Volume);  // unknown action keeps the default
}

void testAppProfiles() {
  Settings s = Settings::defaults();
  AppProfile vlc;
  vlc.exe = "vlc.exe";
  vlc.name = "VLC media player";
  vlc.edges = s.edges;
  vlc.edge(Edge::Top) = {Action::Seek, 9, 100, 4, true, "", "", true};
  vlc.edge(Edge::Bottom).action = Action::Scroll;
  s.apps.push_back(vlc);
  AppProfile chrome;
  chrome.exe = "chrome.exe";
  chrome.name = "Google Chrome";
  chrome.edges = s.edges;
  chrome.edge(Edge::Top) = {Action::Keys, 6, 100, 10, false, "Ctrl+Tab", "Ctrl+Shift+Tab"};
  s.apps.push_back(chrome);

  const Settings back = parseSettings(serializeSettings(s));
  CHECK(back == s);
  CHECK(back.apps.size() == 2 && back.apps[0].exe == "vlc.exe" && back.apps[1].exe == "chrome.exe");
  CHECK(back.findApp("C:\\Program Files\\VideoLAN\\VLC\\VLC.EXE") == &back.apps[0]);
  CHECK(back.findApp("notepad.exe") == nullptr);
  CHECK(back.edgesFor("chrome.exe")[static_cast<int>(Edge::Top)].keyForward == "Ctrl+Tab");
  CHECK(&back.edgesFor("explorer.exe") == &back.edges);

  // Hand-written: a short section borrows the rest from the main edges,
  // wherever they are in the file.
  const Settings hand = parseSettings(
      "[APP: Code.exe]\n"
      "top.action = tabs\n"
      "sideways.action = zoom\n"
      "left.zone_mm = 12\n"
      "[left]\n"
      "action = volume\n"
      "[app:]\n"
      "name = nothing\n"
      "[app: code.exe]\n"
      "name = Visual Studio Code\n");
  CHECK(hand.apps.size() == 1);
  const AppProfile& code = hand.apps[0];
  CHECK(code.exe == "code.exe" && code.name == "Visual Studio Code");
  CHECK(code.edge(Edge::Top).action == Action::Tabs);
  CHECK(code.edge(Edge::Left).action == Action::Volume);  // from [left], read later
  CHECK(code.edge(Edge::Left).zoneMm == 12);
  CHECK(code.edge(Edge::Right).action == Action::Volume);  // the default right edge
  CHECK(exeKey("D:/Tools/My App.EXE") == "my app.exe");
}

void testNewActions() {
  Action a = Action::None;
  CHECK(parseAction("Scroll", a) && a == Action::Scroll);
  CHECK(parseAction("desktops", a) && a == Action::Desktops);
  CHECK(parseAction("apps", a) && a == Action::Apps);
  CHECK(parseAction("app_volume", a) && a == Action::AppVolume);
  CHECK(isContinuous(Action::AppVolume) && !isStepped(Action::AppVolume));
  CHECK(isSmooth(Action::Scroll) && !isStepped(Action::Scroll) && !isContinuous(Action::Scroll));
  CHECK(isStepped(Action::Desktops) && isStepped(Action::Apps) && isStepped(Action::Keys));
  CHECK(!isStepped(Action::None) && !isStepped(Action::Volume));
  for (int i = 0; i < kActionCount; ++i) {
    Action back = Action::None;
    CHECK(parseAction(actionId(static_cast<Action>(i)), back) && back == static_cast<Action>(i));
    CHECK(defaultStepMm(static_cast<Action>(i)) >= kMinStepMm);
  }
  Settings s = parseSettings("[right]\naction = apps\nspeed_sensitive = yes\n");
  CHECK(s.edge(Edge::Right).action == Action::Apps && s.edge(Edge::Right).speedSensitive);
}

void testMtParserContactSize() {
  using namespace evdev;
  MtParser p;
  p.configure({0, 1200, 12}, {0, 800, 12}, 2, 0, {0, 255, 0});  // size in X units
  p.feed(kEvAbs, kAbsMtTrackingId, 1);
  p.feed(kEvAbs, kAbsMtPositionX, 600);
  p.feed(kEvAbs, kAbsMtPositionY, 400);
  p.feed(kEvAbs, kAbsMtTouchMajor, 120);
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(std::fabs(p.contacts()[0].sizeMm - 10) < 1e-9);
  p.feed(kEvAbs, kAbsMtTrackingId, -1);
  p.feed(kEvSyn, kSynReport, 0);
  p.feed(kEvAbs, kAbsMtTrackingId, 2);  // a new touch doesn't inherit the old size
  CHECK(p.feed(kEvSyn, kSynReport, 0));
  CHECK(p.contacts()[0].sizeMm == 0);

  MtParser unknown;  // no resolution anywhere: sizes can't be trusted
  unknown.configure({0, 1200, 0}, {0, 800, 0}, 2, 0, {0, 255, 0});
  unknown.feed(kEvAbs, kAbsMtTrackingId, 1);
  unknown.feed(kEvAbs, kAbsMtTouchMajor, 200);
  unknown.feed(kEvSyn, kSynReport, 0);
  CHECK(unknown.contacts()[0].sizeMm == 0);
}

void testScrollGlides() {
  ScrollCoaster flick;
  double now = 0;
  for (int i = 0; i < 15; ++i) flick.add(0.5, now += 8);  // 62.5 notches a second
  CHECK(std::fabs(flick.velocity() - 62.5) < 6);
  CHECK(flick.release(now += 4));
  double total = 0, last = 1e9;
  bool shrinking = true;
  int ticks = 0;
  while (flick.gliding() && ticks < 1000) {
    const double d = flick.tick(now += 8);
    shrinking &= d <= last + 1e-12 && d >= 0;
    last = d;
    total += d;
    ++ticks;
  }
  CHECK(shrinking);  // slows down, never back up
  CHECK(total > 14 && total < 22);  // about speed x decay time: 62.5/s x 0.33 s
  CHECK(ticks * 8 < 2500);          // and stops by itself

  ScrollCoaster back;  // the other way
  now = 0;
  for (int i = 0; i < 15; ++i) back.add(-0.5, now += 8);
  CHECK(back.release(now += 8));
  CHECK(back.tick(now += 8) < 0);

  ScrollCoaster slow;  // a careful slide doesn't glide
  now = 0;
  for (int i = 0; i < 40; ++i) slow.add(0.02, now += 8);
  CHECK(!slow.release(now += 8));
  CHECK(slow.tick(now += 8) == 0);

  ScrollCoaster paused;  // the finger stopped before it lifted
  now = 0;
  for (int i = 0; i < 15; ++i) paused.add(0.5, now += 8);
  CHECK(!paused.release(now += 150));

  ScrollCoaster touched;  // a new touch stops the glide
  now = 0;
  for (int i = 0; i < 15; ++i) touched.add(0.5, now += 8);
  CHECK(touched.release(now += 8));
  touched.tick(now += 8);
  touched.stop();
  CHECK(!touched.gliding() && touched.tick(now += 8) == 0);
}

void testPopupSettingsParsing() {
  Settings s = parseSettings(
      "[general]\n"
      "show_osd = false\n"  // older files kept the popup switch here
      "theme = DARK\n"
      "[popup]\n"
      "style = tile\n"
      "position = Bottom_Left\n"
      "size_percent = 1000\n"
      "accent = 12ab3G\n"
      "theme = sideways\n");
  CHECK(!s.popup.show);
  CHECK(s.theme == Appearance::Dark);
  CHECK(s.popup.style == PopupStyle::Tile);
  CHECK(s.popup.position == PopupPosition::BottomLeft);
  CHECK(s.popup.sizePercent == kMaxPopupSize);   // clamped
  CHECK(s.popup.systemAccent);                   // bad colour ignored
  CHECK(s.popup.theme == Appearance::Auto);      // bad theme ignored

  Settings c = parseSettings("[popup]\naccent = #12ab3f\n");
  CHECK(!c.popup.systemAccent);
  CHECK(c.popup.accent == 0x12AB3F);
  CHECK(positionForEdge(Edge::Left) == PopupPosition::Left);
  CHECK(positionForEdge(Edge::Bottom) == PopupPosition::Bottom);
}

}  // namespace

int main() {
  const std::vector<std::pair<const char*, std::function<void()>>> tests = {
      {"right edge swipe up", testRightEdgeSwipeUp},
      {"left edge swipe down is negative", testLeftEdgeSwipeDownIsNegative},
      {"invert", testInvert},
      {"top edge swipe right", testTopEdgeSwipeRight},
      {"moving inward is a normal cursor move", testMovingInwardIsNormalCursor},
      {"diagonal from edge is a normal cursor move", testDiagonalFromEdgeIsNormalCursor},
      {"middle of pad ignored", testMiddleOfPadIgnored},
      {"corner picks direction", testCornerPicksDirection},
      {"unassigned edge ignored", testUnassignedEdgeIgnored},
      {"disabled", testDisabled},
      {"second finger during candidate releases", testSecondFingerDuringCandidateReleases},
      {"second finger during active ends", testSecondFingerDuringActiveEnds},
      {"click during candidate releases", testClickDuringCandidateReleases},
      {"tap in zone", testTapInZone},
      {"resting finger lets go", testRestingFingerLetsGo},
      {"waits to settle before deciding", testWaitsToSettleBeforeDeciding},
      {"flagged palm ignored", testFlaggedPalmIgnored},
      {"palm elsewhere doesn't block a finger", testPalmElsewhereDoesntBlockFinger},
      {"palm flagged late cancels", testPalmFlaggedLateCancels},
      {"palm during candidate releases", testPalmDuringCandidateReleases},
      {"typing guard", testTypingGuard},
      {"gesture actions: continuous", testGestureActionsContinuous},
      {"gesture actions: stepped", testGestureActionsStepped},
      {"multitouch parser", testMtParser},
      {"zone width", testZoneWidth},
      {"settings round trip", testSettingsRoundTrip},
      {"settings parsing is forgiving", testSettingsParsingIsForgiving},
      {"popup settings parsing", testPopupSettingsParsing},
      {"gesture actions: scroll", testGestureActionsScroll},
      {"speed gain", testSpeedGain},
      {"jitter doesn't nudge the level", testJitterDoesntNudgeTheLevel},
      {"speed is measured", testSpeedIsMeasured},
      {"resting thumb doesn't block a swipe", testRestingThumbDoesntBlockASwipe},
      {"fresh thumb still blocks", testFreshThumbStillBlocks},
      {"two-finger scroll after a pause", testTwoFingerScrollAfterAPause},
      {"woken resting touch doesn't swipe", testWokenRestingTouchDoesntSwipe},
      {"big contact is a palm", testBigContactIsAPalm},
      {"candidate started once", testCandidateStartedOnce},
      {"set edges switches profile", testSetEdgesSwitchesProfile},
      {"app profiles", testAppProfiles},
      {"new actions", testNewActions},
      {"multitouch parser: contact size", testMtParserContactSize},
      {"random touches stay consistent", testRandomTouchesStayConsistent},
      {"scroll glides", testScrollGlides},
  };
  for (const auto& [name, fn] : tests) {
    int before = failures;
    fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
  }
  std::printf("\n%d failure(s)\n", failures);
  return failures == 0 ? 0 : 1;
}
