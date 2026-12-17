// Tests for the platform-independent gesture engine and settings parser.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "core/gesture.hpp"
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

// Drives the engine with one finger and records what comes out.
struct Driver {
  GestureEngine engine;
  std::vector<GestureEvent> events;
  bool suppress = false;
  bool released = false;

  explicit Driver(const Settings& s = Settings::defaults()) { engine.setSettings(s); }

  void frame(std::vector<Contact> contacts, bool button = false) {
    EngineResult r = engine.update(contacts, button, kPad);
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

void testRestingFingerStaysCandidate() {
  Driver d;
  for (int i = 0; i < 50; ++i) d.frame({{1, 117 + (i % 2) * 0.3, 40}});
  CHECK(d.engine.state() == GestureEngine::State::Candidate);
  CHECK(d.events.empty());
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
      {"resting finger stays candidate", testRestingFingerStaysCandidate},
      {"zone width", testZoneWidth},
      {"settings round trip", testSettingsRoundTrip},
      {"settings parsing is forgiving", testSettingsParsingIsForgiving},
      {"popup settings parsing", testPopupSettingsParsing},
  };
  for (const auto& [name, fn] : tests) {
    int before = failures;
    fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
  }
  std::printf("\n%d failure(s)\n", failures);
  return failures == 0 ? 0 : 1;
}
