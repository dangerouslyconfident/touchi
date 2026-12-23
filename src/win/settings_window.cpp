#include "win/settings_window.hpp"

#include <commdlg.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <string>
#include <tuple>
#include <utility>

#include "win/autostart.hpp"
#include "win/foreground.hpp"
#include "win/popup_render.hpp"
#include "win/theme.hpp"
#include "win/tray.hpp"

namespace touchi {
namespace {

using ui::Align;
using ui::Color;
using ui::Label;
using ui::Rect;
using ui::textStyle;

constexpr wchar_t kWindowClass[] = L"TouchiSettings";
constexpr DWORD kWindowStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
constexpr float kClientW = 1080, kClientH = 648;  // DIPs
constexpr float kSidebar = 236;
constexpr float kContentTop = 108;
constexpr UINT_PTR kAnimTimer = 1;
constexpr UINT_PTR kTryTimer = 2;
constexpr int kTrySteps = 36;
constexpr ULONGLONG kPageAnimMs = 220;  // a new page fades in and rises into place
constexpr float kPageRise = 12;
constexpr ULONGLONG kNavAnimMs = 280;   // the sidebar's marker sliding to the new page

constexpr wchar_t kGlyphTouchpad = 0xEFA5;
constexpr wchar_t kGlyphScreen = 0xE7F4;
constexpr wchar_t kGlyphSettings = 0xE713;
constexpr wchar_t kGlyphInfo = 0xE946;
constexpr wchar_t kGlyphPalette = 0xE790;
constexpr wchar_t kGlyphPower = 0xE7E8;
constexpr wchar_t kGlyphShield = 0xE7EF;
constexpr wchar_t kGlyphFolder = 0xE838;
constexpr wchar_t kGlyphUndo = 0xE777;
constexpr wchar_t kGlyphPlay = 0xE768;
constexpr wchar_t kGlyphLightbulb = 0xE82F;
constexpr wchar_t kGlyphKeyboard = 0xE765;
constexpr wchar_t kGlyphApps = 0xE74C;

// The action tiles, in reading order: levels, media, moving around, then custom keys.
constexpr Action kTileOrder[kActionCount] = {
    Action::None,       Action::Volume, Action::AppVolume,
    Action::Brightness, Action::Seek,   Action::Tracks,
    Action::Zoom,       Action::Scroll, Action::Tabs,
    Action::Apps,       Action::Desktops, Action::Keys,
};

int tileFor(Action a) {
  for (int i = 0; i < kActionCount; ++i)
    if (kTileOrder[i] == a) return i;
  return 0;
}

// Choices for ignoring swipes after typing, in seconds.
constexpr double kTypingGuardChoices[] = {0, 0.25, 0.5, 1};

Color white(float a) { return {1, 1, 1, a}; }
Color black(float a) { return {0, 0, 0, a}; }

float easeOut(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return 1 - (1 - t) * (1 - t) * (1 - t);
}

ui::TextStyle wrapped(float size) {
  ui::TextStyle s = textStyle(size);
  s.wrap = true;
  s.valign = Align::Start;
  return s;
}

const wchar_t* shortLabel(Action a) {
  switch (a) {
    case Action::None: return L"Off";
    case Action::Volume: return L"Volume";
    case Action::Brightness: return L"Brightness";
    case Action::Seek: return L"Seek";
    case Action::Tracks: return L"Tracks";
    case Action::Zoom: return L"Zoom";
    case Action::Tabs: return L"Tabs";
    case Action::Keys: return L"Keys";
    case Action::Scroll: return L"Scroll";
    case Action::Desktops: return L"Desktops";
    case Action::Apps: return L"Apps";
    case Action::AppVolume: return L"App volume";
  }
  return L"";
}

const wchar_t* tileLabel(Action a) {
  switch (a) {
    case Action::None: return L"Nothing";
    case Action::Volume: return L"Volume";
    case Action::Brightness: return L"Brightness";
    case Action::Seek: return L"Seek video";
    case Action::Tracks: return L"Tracks";
    case Action::Zoom: return L"Zoom";
    case Action::Tabs: return L"Switch tabs";
    case Action::Keys: return L"Custom keys";
    case Action::Scroll: return L"Scroll";
    case Action::Desktops: return L"Desktops";
    case Action::Apps: return L"Switch apps";
    case Action::AppVolume: return L"App volume";
  }
  return L"";
}

const wchar_t* edgeWord(Edge e) {
  switch (e) {
    case Edge::Left: return L"left";
    case Edge::Right: return L"right";
    case Edge::Top: return L"top";
    case Edge::Bottom: return L"bottom";
  }
  return L"";
}

// Which way is "forward" for an edge, in words.
std::pair<const wchar_t*, const wchar_t*> directions(Edge edge, bool invert) {
  const wchar_t* forward = runsVertically(edge) ? L"up" : L"right";
  const wchar_t* backward = runsVertically(edge) ? L"down" : L"left";
  if (invert) std::swap(forward, backward);
  return {forward, backward};
}

std::wstring hintFor(Edge edge, const EdgeSettings& s) {
  auto [fwd, back] = directions(edge, s.invert);
  wchar_t buf[320];
  switch (s.action) {
    case Action::None:
      return L"This edge does nothing. Pick an action to use it.";
    case Action::Volume:
      std::swprintf(buf, 320, L"Slide %ls to turn the volume up, %ls to turn it down.", fwd, back);
      break;
    case Action::Brightness:
      std::swprintf(buf, 320,
                    L"Slide %ls to brighten, %ls to dim. Works on the screen the pointer is on, "
                    L"including monitors that support DDC/CI.",
                    fwd, back);
      break;
    case Action::Seek:
      std::swprintf(buf, 320,
                    L"Slide %ls to skip forward, %ls to skip back. Sends the arrow keys, which "
                    L"most video players and sites use.",
                    fwd, back);
      break;
    case Action::Tracks:
      std::swprintf(buf, 320, L"Slide %ls for the next track, %ls for the previous one.", fwd, back);
      break;
    case Action::Zoom:
      std::swprintf(buf, 320, L"Slide %ls to zoom in, %ls to zoom out, wherever Ctrl + scroll zooms.",
                    fwd, back);
      break;
    case Action::Tabs:
      std::swprintf(buf, 320, L"Slide %ls for the next tab, %ls for the previous one.", fwd, back);
      break;
    case Action::Scroll:
      std::swprintf(buf, 320,
                    L"Slide along the edge to scroll the window under the pointer, smoothly. The "
                    L"page moves %ls, like %ls.",
                    s.invert ? L"against your finger" : L"with your finger",
                    s.invert ? L"a mouse wheel" : L"two-finger scrolling");
      break;
    case Action::Desktops:
      std::swprintf(buf, 320, L"Slide %ls for the next virtual desktop, %ls for the previous one.",
                    fwd, back);
      break;
    case Action::Apps:
      std::swprintf(buf, 320,
                    L"Like Alt+Tab: keep your finger down and slide %ls or %ls to move through "
                    L"your open apps, then lift it to switch.",
                    fwd, back);
      break;
    case Action::AppVolume:
      std::swprintf(buf, 320,
                    L"Slide %ls to turn up the app in front, %ls to turn it down, as in the volume "
                    L"mixer. Everything else stays as loud as it was.",
                    fwd, back);
      break;
    case Action::Keys:
      return L"";
  }
  return buf;
}

std::wstring format(const wchar_t* pattern, double v) {
  wchar_t buf[32];
  std::swprintf(buf, 32, pattern, v);
  return buf;
}

OsdInfo sampleInfo(const PopupSettings&) {
  OsdInfo info;
  info.action = Action::Volume;
  info.edge = Edge::Right;
  info.level = 0.6;
  return info;
}

// ------------------------------------------------------------------ custom widgets

class AppBadge : public ui::Widget {
 public:
  void paint(ui::Canvas& c, const ui::PaintState&) override { drawAppBadge(c, rect); }
  bool hit(float, float) const override { return false; }
};

// The accent marker beside the current page in the sidebar. When the page
// changes it slides to the new one, its leading end running ahead a little.
class NavIndicator : public ui::Widget {
 public:
  bool hit(float, float) const override { return false; }
  bool animating(ULONGLONG now) const override { return start_ != 0 && now - start_ < kNavAnimMs; }

  // `y` is the centre of the item to mark.
  void moveTo(float y, bool animate) {
    if (placed_ && y == to_) return;
    const ULONGLONG now = GetTickCount64();
    std::tie(fromTop_, fromBottom_) = span(now);
    to_ = y;
    start_ = animate && placed_ ? now : 0;
    placed_ = true;
    if (start_ && host) host->animate();
    invalidate();
  }

  void paint(ui::Canvas& c, const ui::PaintState& s) override {
    if (!placed_) return;
    const auto [top, bottom] = span(s.now);
    c.fillRound({rect.x, top, 3, bottom - top}, 1.5f, s.p.accent);
  }

 private:
  static constexpr float kHalf = 8;

  std::pair<float, float> span(ULONGLONG now) const {
    const float toTop = to_ - kHalf, toBottom = to_ + kHalf;
    if (!animating(now)) return {toTop, toBottom};
    const float t = static_cast<float>(now - start_) / kNavAnimMs;
    const float lead = easeOut(t / 0.7f), trail = easeOut((t - 0.25f) / 0.75f);
    const bool down = toTop > fromTop_;
    return {fromTop_ + (toTop - fromTop_) * (down ? trail : lead),
            fromBottom_ + (toBottom - fromBottom_) * (down ? lead : trail)};
  }

  bool placed_ = false;
  float fromTop_ = 0, fromBottom_ = 0, to_ = 0;
  ULONGLONG start_ = 0;
};

class PadView : public ui::Widget {
 public:
  PadView(const SettingsState* st, std::function<void(Edge)> onSelect)
      : st_(st), onSelect_(std::move(onSelect)) {}

  bool focusable() const override { return true; }

  void paint(ui::Canvas& c, const ui::PaintState& s) override {
    const ui::Palette& p = s.p;
    c.fillRound(rect, 8, p.card);
    c.strokeRound(rect, 8, p.cardStroke);

    // Header: what this is, and whether fingers are being seen right now.
    c.text(L"Your touchpad", {rect.x + 16, rect.y + 10, 200, 20}, textStyle(12), p.text2);
    size_t fingers = 0, palms = 0, resting = 0;
    if (st_->hasLive)
      for (size_t i = 0; i < st_->live.contacts.size(); ++i)
        ++(st_->live.contacts[i].palm ? palms : isResting(i) ? resting : fingers);
    std::wstring status = L"Touch it to try";
    Color statusColor = p.text3;
    const wchar_t* ignored = palms > 0 ? L"palm ignored" : resting > 0 ? L"resting finger ignored" : nullptr;
    if (ignored && fingers == 0) {
      status = ignored;
      status[0] = static_cast<wchar_t>(std::towupper(status[0]));
      statusColor = p.text2;
    }
    if (fingers > 0) {
      status = fingers == 1 ? L"1 finger" : std::to_wstring(fingers) + L" fingers";
      if (ignored) status += std::wstring(L", ") + ignored;
      statusColor = p.text2;
      const float w = c.measure(status, textStyle(12)).width;
      c.fillCircle(rect.right() - 16 - w - 10, rect.y + 20, 4, p.accent);
    }
    c.text(status, {rect.right() - 216, rect.y + 10, 200, 20},
           textStyle(12, DWRITE_FONT_WEIGHT_REGULAR, Align::End), statusColor);

    const Geometry g = geometry();
    const float radius = std::min(g.pad.w, g.pad.h) * 0.07f;
    c.fillRound(g.pad, radius, p.dark ? white(0.045f) : black(0.03f));
    c.pushRoundClip(g.pad, radius);
    for (Edge e : kAllEdges) {
      const bool assigned = st_->editEdge(e).action != Action::None;
      const bool active = st_->hasLive && st_->live.active && st_->live.edge == e;
      float a = assigned ? (p.dark ? 0.26f : 0.2f) : 0.05f;
      if (hover_ == static_cast<int>(e)) a += 0.1f;
      if (st_->selected == e) a += assigned ? 0.16f : 0.06f;
      Color fill = assigned ? p.accent.alpha(a) : p.text.alpha(a);
      if (active) fill = p.accent.alpha(0.9f);
      c.fillRect(band(g, e), fill);
    }
    c.strokeRound(band(g, st_->selected), 0, p.accent, 2);
    c.popLayer();
    c.strokeRound(g.pad, radius, p.strongStroke.fade(0.5f), 1.5f);

    // Labels: inside the zone when it's wide enough, just inside the pad otherwise.
    for (Edge e : kAllEdges) {
      const bool assigned = st_->editEdge(e).action != Action::None;
      const bool active = st_->hasLive && st_->live.active && st_->live.edge == e;
      const Rect r = band(g, e);
      const float thickness = runsVertically(e) ? r.w : r.h;
      const bool inside = thickness >= 18;
      float cx = r.cx(), cy = r.cy();
      if (!inside) {
        if (e == Edge::Left) cx = r.right() + 10;
        if (e == Edge::Right) cx = r.x - 10;
        if (e == Edge::Top) cy = r.bottom() + 10;
        if (e == Edge::Bottom) cy = r.y - 10;
      }
      const Color ink = active ? p.onAccent : assigned ? p.text : p.text3;
      const D2D1_MATRIX_3X2_F saved = c.transform();
      if (runsVertically(e))
        c.setTransform(D2D1::Matrix3x2F::Rotation(e == Edge::Left ? -90.0f : 90.0f,
                                                  D2D1::Point2F(cx, cy)) *
                       saved);
      c.text(shortLabel(st_->editEdge(e).action), {cx - 100, cy - 10, 200, 20},
             textStyle(12, st_->selected == e ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_REGULAR,
                       Align::Center),
             ink);
      c.setTransform(saved);
    }

    // Fingers, from the live touchpad feed.
    if (st_->hasLive && st_->live.size.width > 0 && st_->live.size.height > 0) {
      const float r = std::clamp(4.5f * g.scale, 7.0f, 15.0f);
      for (size_t i = 0; i < st_->live.contacts.size(); ++i) {
        const Contact& f = st_->live.contacts[i];
        const float x = g.pad.x + static_cast<float>(f.x / st_->live.size.width) * g.pad.w;
        const float y = g.pad.y + static_cast<float>(f.y / st_->live.size.height) * g.pad.h;
        if (f.palm || isResting(i)) {  // a hollow ring: seen, and ignored
          const float ring = f.palm ? r * 1.7f : r;
          c.fillCircle(x, y, ring, p.text.alpha(0.06f));
          c.strokeCircle(x, y, ring, p.text3, 1.5f);
          continue;
        }
        const Color fill = st_->live.active      ? p.accent
                           : st_->live.candidate ? p.accent.alpha(0.6f)
                                                 : p.text.alpha(0.4f);
        c.fillCircle(x, y, r + 1, black(p.dark ? 0.35f : 0.12f));  // lifts it off the zone colour
        c.fillCircle(x, y, r, fill);
        c.strokeCircle(x, y, r - 1, white(0.95f), 2);
      }
    }
    if (s.focused) c.strokeRound(g.pad.inset(-5), radius + 5, p.focus, 2);

    // Footer: which touchpad this is.
    std::wstring details = L"No precision touchpad found";
    if (st_->pad.present) {
      wchar_t size[96];
      std::swprintf(size, 96, L"%.0f \u00D7 %.0f mm%ls", st_->pad.size.width, st_->pad.size.height,
                    st_->pad.sizeMeasured ? L"" : L" (estimated)");
      details = st_->pad.name + L"  \u00B7  " + size;
    }
    c.text(details, {rect.x + 16, rect.bottom() - 34, rect.w - 32, 20},
           textStyle(12, DWRITE_FONT_WEIGHT_REGULAR, Align::Center), p.text3);
  }

  void onHover(float x, float y) override {
    const int e = edgeAt(x, y);
    if (e != hover_) {
      hover_ = e;
      invalidate();
    }
  }
  void onLeave() override {
    hover_ = -1;
    invalidate();
  }
  void onPress(float x, float y) override {
    const int e = edgeAt(x, y);
    if (e >= 0 && onSelect_) onSelect_(static_cast<Edge>(e));
  }
  bool onKey(UINT vk) override {
    switch (vk) {
      case VK_LEFT: onSelect_(Edge::Left); return true;
      case VK_RIGHT: onSelect_(Edge::Right); return true;
      case VK_UP: onSelect_(Edge::Top); return true;
      case VK_DOWN: onSelect_(Edge::Bottom); return true;
    }
    return false;
  }

 private:
  struct Geometry {
    Rect pad;
    float scale = 1;  // DIPs per mm
  };

  Geometry geometry() const {
    const Rect area{rect.x + 24, rect.y + 44, rect.w - 48, rect.h - 88};  // header, footer
    const double W = st_->pad.size.width > 0 ? st_->pad.size.width : 105;
    const double H = st_->pad.size.height > 0 ? st_->pad.size.height : 70;
    Geometry g;
    g.scale = static_cast<float>(std::min(area.w / W, area.h / H));
    const float w = static_cast<float>(W * g.scale), h = static_cast<float>(H * g.scale);
    g.pad = {area.cx() - w / 2, area.cy() - h / 2, w, h};
    return g;
  }

  Rect band(const Geometry& g, Edge e) const {
    const float z = static_cast<float>(st_->editEdge(e).zoneMm) * g.scale;
    switch (e) {
      case Edge::Left: return {g.pad.x, g.pad.y, z, g.pad.h};
      case Edge::Right: return {g.pad.right() - z, g.pad.y, z, g.pad.h};
      case Edge::Top: return {g.pad.x, g.pad.y, g.pad.w, z};
      case Edge::Bottom: return {g.pad.x, g.pad.bottom() - z, g.pad.w, z};
    }
    return {};
  }

  bool isResting(size_t i) const {
    return i < st_->live.resting.size() && st_->live.resting[i];
  }

  int edgeAt(float x, float y) const {
    const Geometry g = geometry();
    const Rect area = g.pad.inset(-16);
    if (!area.contains(x, y)) return -1;
    // The nearest edge wins: anywhere on the pad picks something.
    const float d[kEdgeCount] = {x - g.pad.x, g.pad.right() - x, y - g.pad.y, g.pad.bottom() - y};
    int best = 0;
    for (int i = 1; i < kEdgeCount; ++i)
      if (d[i] < d[best]) best = i;
    return best;
  }

  const SettingsState* st_;
  std::function<void(Edge)> onSelect_;
  int hover_ = -1;
};

// The four popup styles, each drawn for real, side by side.
class StyleGallery : public ui::Widget {
 public:
  StyleGallery(const SettingsState* st, std::function<void(PopupStyle)> onChange)
      : st_(st), onChange_(std::move(onChange)) {}

  bool focusable() const override { return enabled; }

  void paint(ui::Canvas& c, const ui::PaintState& s) override {
    const ui::Palette& p = s.p;
    const PopupSettings& ps = st_->settings.popup;
    for (int i = 0; i < kPopupStyleCount; ++i) {
      const Rect r = cell(i);
      const bool sel = static_cast<int>(ps.style) == i;
      Color fill = p.card;
      if (sel) fill = p.accent.alpha(p.dark ? 0.14f : 0.08f);
      else if (i == hover_) fill = p.cardHover;
      c.fillRound(r, 8, fill);
      c.strokeRound(r, 8, sel ? p.accent : p.cardStroke, sel ? 1.5f : 1.0f);

      PopupLook look = popupLook(ps, st_->appDark);
      look.style = static_cast<PopupStyle>(i);
      const OsdInfo info = sampleInfo(ps);
      const D2D1_SIZE_F size = popupSize(look, info);
      const Rect area{r.x + 12, r.y + 10, r.w - 24, r.h - 44};
      const float k = std::min({area.w / size.width, area.h / size.height, 1.0f});
      const float w = size.width * k, h = size.height * k;
      drawPopup(c, {area.cx() - w / 2, area.cy() - h / 2, w, h}, look, info, false);

      c.text(widen(popupStyleName(static_cast<PopupStyle>(i))), {r.x, r.bottom() - 30, r.w, 22},
             textStyle(13, sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_REGULAR, Align::Center),
             sel ? p.text : p.text2);
      if (sel && s.focused) c.strokeRound(r.inset(-3), 11, p.focus, 2);
    }
  }

  void onHover(float x, float y) override {
    const int i = indexAt(x, y);
    if (i != hover_) {
      hover_ = i;
      invalidate();
    }
  }
  void onLeave() override {
    hover_ = -1;
    invalidate();
  }
  void onRelease(float x, float y, bool inside) override {
    const int i = indexAt(x, y);
    if (inside && i >= 0) choose(i);
  }
  bool onKey(UINT vk) override {
    const int cur = static_cast<int>(st_->settings.popup.style);
    switch (vk) {
      case VK_LEFT: choose(cur - 1); return true;
      case VK_RIGHT: choose(cur + 1); return true;
      case VK_UP: choose(cur - 2); return true;
      case VK_DOWN: choose(cur + 2); return true;
    }
    return false;
  }

 private:
  Rect cell(int i) const {
    const float gap = 10;
    const float w = (rect.w - gap) / 2, h = (rect.h - gap) / 2;
    return {rect.x + (i % 2) * (w + gap), rect.y + (i / 2) * (h + gap), w, h};
  }
  int indexAt(float x, float y) const {
    for (int i = 0; i < kPopupStyleCount; ++i)
      if (cell(i).contains(x, y)) return i;
    return -1;
  }
  void choose(int i) {
    if (i < 0 || i >= kPopupStyleCount) return;
    if (onChange_) onChange_(static_cast<PopupStyle>(i));
  }

  const SettingsState* st_;
  std::function<void(PopupStyle)> onChange_;
  int hover_ = -1;
};

// A little screen with nine spots for where the popup goes.
class PositionPicker : public ui::Widget {
 public:
  PositionPicker(const SettingsState* st, std::function<void(PopupPosition)> onChange)
      : st_(st), onChange_(std::move(onChange)) {}

  bool focusable() const override { return enabled; }

  void paint(ui::Canvas& c, const ui::PaintState& s) override {
    const ui::Palette& p = s.p;
    c.fillRound(rect, 8, p.dark ? white(0.04f) : black(0.025f));
    c.strokeRound(rect, 8, p.strongStroke.fade(enabled ? 0.45f : 0.25f), 1.5f);
    const PopupSettings& ps = st_->settings.popup;
    for (int i = 0; i < kPopupPositionCount; ++i) {
      const auto [x, y] = spot(i);
      const bool sideSpot = i == 1 || i == 3 || i == 5 || i == 7;
      if (!enabled) {
        // Following the edge: the four side spots are where it can go.
        if (sideSpot) {
          const bool vertical = i == 3 || i == 5;
          const Rect pill = vertical ? Rect{x - 3, y - 9, 6, 18} : Rect{x - 10, y - 3, 20, 6};
          c.fillRound(pill, 3, p.accent.alpha(0.55f));
        } else {
          c.fillCircle(x, y, 2.5f, p.textDisabled);
        }
        continue;
      }
      if (static_cast<int>(ps.position) == i) {
        const bool vertical = ps.style == PopupStyle::Vertical;
        const Rect pill = vertical ? Rect{x - 4, y - 11, 8, 22} : Rect{x - 13, y - 4, 26, 8};
        c.fillRound(pill, 4, p.accent);
        if (s.focused) c.strokeRound(pill.inset(-4), 8, p.focus, 1.5f);
      } else if (i == hover_) {
        c.fillCircle(x, y, 5, p.accent.alpha(0.5f));
      } else {
        c.fillCircle(x, y, 3, p.text3);
      }
    }
  }

  void onHover(float x, float y) override {
    const int i = indexAt(x, y);
    if (i != hover_) {
      hover_ = i;
      invalidate();
    }
  }
  void onLeave() override {
    hover_ = -1;
    invalidate();
  }
  void onRelease(float x, float y, bool inside) override {
    const int i = indexAt(x, y);
    if (inside && i >= 0 && enabled && onChange_) onChange_(static_cast<PopupPosition>(i));
  }
  bool onKey(UINT vk) override {
    int i = static_cast<int>(st_->settings.popup.position);
    int col = i % 3, row = i / 3;
    switch (vk) {
      case VK_LEFT: col = std::max(0, col - 1); break;
      case VK_RIGHT: col = std::min(2, col + 1); break;
      case VK_UP: row = std::max(0, row - 1); break;
      case VK_DOWN: row = std::min(2, row + 1); break;
      default: return false;
    }
    if (onChange_) onChange_(static_cast<PopupPosition>(row * 3 + col));
    return true;
  }

 private:
  std::pair<float, float> spot(int i) const {
    const Rect in = rect.inset(22, 16);
    return {in.x + (i % 3) * in.w / 2, in.y + (i / 3) * in.h / 2};
  }
  int indexAt(float x, float y) const {
    int best = -1;
    float bestD = 22 * 22;
    for (int i = 0; i < kPopupPositionCount; ++i) {
      const auto [sx, sy] = spot(i);
      const float d = (sx - x) * (sx - x) + (sy - y) * (sy - y);
      if (d < bestD) {
        bestD = d;
        best = i;
      }
    }
    return best;
  }

  const SettingsState* st_;
  std::function<void(PopupPosition)> onChange_;
  int hover_ = -1;
};

// The popup as it will look on screen, at its place on a pretend desktop.
class PopupPreview : public ui::Widget {
 public:
  explicit PopupPreview(const SettingsState* st) : st_(st) {}
  bool hit(float, float) const override { return false; }

  void paint(ui::Canvas& c, const ui::PaintState& s) override {
    const ui::Palette& p = s.p;
    const PopupSettings& ps = st_->settings.popup;
    if (p.dark)
      c.fillGradient(rect, 8, Color::rgb(0x1D3B6E), Color::rgb(0x5A2D6E), false);
    else
      c.fillGradient(rect, 8, Color::rgb(0x8EC5FC), Color::rgb(0xE0C3FC), false);
    const float taskbar = 12;
    c.pushRoundClip(rect, 8);
    c.fillRect({rect.x, rect.bottom() - taskbar, rect.w, taskbar}, p.dark ? black(0.45f) : white(0.6f));
    c.popLayer();
    c.strokeRound(rect, 8, p.cardStroke);

    const PopupLook look = popupLook(ps, st_->appDark);
    OsdInfo info = sampleInfo(ps);
    const D2D1_SIZE_F size = popupSize(look, info);
    const float screenW = static_cast<float>(std::max(1L, st_->screen.right - st_->screen.left));
    // A little larger than true scale, so the popup can still be read.
    const float k = rect.w / screenW * 1.4f * static_cast<float>(ps.sizePercent / 100.0);
    const float w = size.width * k, h = size.height * k;
    const float margin = 24 * rect.w / screenW * 1.4f;
    const Rect work{rect.x, rect.y, rect.w, rect.h - taskbar};
    const PopupPosition where = ps.followEdge ? positionForEdge(info.edge) : ps.position;
    const int col = static_cast<int>(where) % 3, row = static_cast<int>(where) / 3;
    const float x = col == 0 ? work.x + margin : col == 1 ? work.cx() - w / 2 : work.right() - margin - w;
    const float y = row == 0 ? work.y + margin : row == 1 ? work.cy() - h / 2 : work.bottom() - margin - h;
    if (!ps.show) c.pushRoundClip(rect, 8, 0.3f);
    drawPopup(c, {x, y, w, h}, look, info, true);
    if (!ps.show) c.popLayer();
  }

 private:
  const SettingsState* st_;
};

}  // namespace

void drawAppBadge(ui::Canvas& c, const Rect& r) {
  const Color tint = Color::rgb(kBrandTop).mix(Color::rgb(kBrandBottom), 0.5f);
  const float k = r.w / 32;
  c.fillGradient(r, 8 * k, tint.mix(white(1), 0.22f), tint.mix(black(1), 0.1f), true);
  const Rect pad{r.x + 5.5f * k, r.y + 8.5f * k, 21 * k, 15 * k};
  c.strokeRound(pad, 3.5f * k, white(0.95f), 1.7f * k);
  const float bx = pad.right() - 5 * k;
  c.line(bx, pad.y + 4.2f * k, bx, pad.bottom() - 4.2f * k, white(1), 2.4f * k);
}

// ================================================================== window

SettingsWindow::SettingsWindow(HINSTANCE instance, std::filesystem::path settingsFile,
                               SettingsHooks hooks)
    : instance_(instance), settingsFile_(std::move(settingsFile)), hooks_(std::move(hooks)) {}

SettingsWindow::~SettingsWindow() {
  if (hwnd_) DestroyWindow(hwnd_);
}

void SettingsWindow::show(const Settings& settings, const PadInfo& pad, bool visible) {
  state_.settings = settings;
  state_.pad = pad;
  if (hwnd_) {
    autostart_->set(hooks_.autostartEnabled && hooks_.autostartEnabled());
    refresh();
    layout();
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
    return;
  }

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);
    registered = true;
  }

  // Open centred on the screen the pointer is on, sized for that screen's DPI,
  // and never taller than the screen: the pages scroll if they must.
  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(monitor, &mi);
  const UINT dpi = dpiForMonitor(monitor);
  RECT rc{0, 0, scaled(static_cast<int>(kClientW), dpi), scaled(static_cast<int>(kClientH), dpi)};
  AdjustWindowRectExForDpi(&rc, kWindowStyle, FALSE, 0, dpi);
  const int w = rc.right - rc.left;
  const int h = std::min<int>(rc.bottom - rc.top, mi.rcWork.bottom - mi.rcWork.top - scaled(16, dpi));
  const int x = (mi.rcWork.left + mi.rcWork.right - w) / 2;
  const int y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;
  const float toDip = 96.0f / dpi;
  state_.screen = {0, 0, static_cast<LONG>((mi.rcMonitor.right - mi.rcMonitor.left) * toDip),
                   static_cast<LONG>((mi.rcMonitor.bottom - mi.rcMonitor.top) * toDip)};

  hwnd_ = CreateWindowExW(0, kWindowClass, L"touchi settings", kWindowStyle, x, y, w, h,
                          nullptr, nullptr, instance_, this);
  if (!hwnd_) return;
  dpi_ = GetDpiForWindow(hwnd_);

  bigIcon_ = createAppIcon(GetSystemMetricsForDpi(SM_CXICON, dpi_), IconStyle::Colour);
  smallIcon_ = createAppIcon(GetSystemMetricsForDpi(SM_CXSMICON, dpi_), IconStyle::Colour);
  SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon_));
  SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon_));

  if (widgets_.empty()) build();
  RECT client{};
  GetClientRect(hwnd_, &client);
  clientW_ = dip(client.right);
  clientH_ = dip(client.bottom);
  scrollY_ = 0;
  applyTheme();
  autostart_->set(hooks_.autostartEnabled && hooks_.autostartEnabled());
  refresh();
  layout();
  if (visible) {
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
  }
  if (hooks_.openChanged) hooks_.openChanged(true);
}

void SettingsWindow::showPage(SettingsPage page) {
  if (page_ != page) {
    page_ = page;
    scrollY_ = 0;
    if (focus_ && focus_->page >= 0) setFocus(nullptr);
    confirmingReset_ = false;
    if (hwnd_) {
      static_cast<NavIndicator*>(navIndicator_)->moveTo(nav_[static_cast<int>(page)]->rect.cy(), true);
      pageShownAt_ = GetTickCount64();
      animate();
    }
  }
  if (!hwnd_) return;
  refresh();
  layout();
}

void SettingsWindow::close() {
  if (hwnd_) DestroyWindow(hwnd_);
}

void SettingsWindow::setSettings(const Settings& settings) {
  const bool themeChanged = settings.theme != state_.settings.theme;
  state_.settings = settings;
  if (!hwnd_) return;
  if (themeChanged) applyTheme();
  refresh();
  layout();
}

void SettingsWindow::setPadInfo(const PadInfo& pad) {
  state_.pad = pad;
  if (!hwnd_) return;
  refresh();
  layout();
}

void SettingsWindow::setLiveFrame(const LiveFrame& frame) {
  state_.live = frame;
  state_.hasLive = true;
  if (hwnd_ && page_ == SettingsPage::Edges) invalidate();
}

// ------------------------------------------------------------------ building

void SettingsWindow::build() {
  using ui::Button;
  using ui::Card;
  using ui::Segmented;
  using ui::Slider;
  using ui::TileGrid;
  using ui::Toggle;
  const auto secondary = Label::Tone::Secondary;

  // Sidebar, on every page.
  badge_ = add<AppBadge>(-1);
  ui::TextStyle wordmark = textStyle(18, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  wordmark.font = ui::Font::Display;
  add<Label>(-1, L"touchi", wordmark)->rect = {62, 15, 168, 24};
  tagline_ = add<Label>(-1, L"", textStyle(12), secondary);
  const wchar_t glyphs[kSettingsPageCount] = {kGlyphTouchpad, kGlyphScreen, kGlyphSettings, kGlyphInfo};
  const wchar_t* names[kSettingsPageCount] = {L"Edges", L"Popup", L"General", L"About"};
  for (int i = 0; i < kSettingsPageCount; ++i)
    nav_[i] = add<ui::NavItem>(-1, glyphs[i], names[i],
                               [this, i] { showPage(static_cast<SettingsPage>(i)); });
  navIndicator_ = add<NavIndicator>(-1);
  masterCard_ = add<Card>(-1, 0, L"Edge gestures", L"");
  master_ = add<Toggle>(-1, [this](bool on) {
    state_.settings.enabled = on;
    commit();
  });
  master_->showState = false;

  // Page headers.
  const wchar_t* subtitles[kSettingsPageCount] = {
      L"Choose what sliding along each edge of the touchpad does.",
      L"The panel that shows the level, or the steps, while you slide.",
      L"How touchi looks and starts.",
      L"",
  };
  for (int i = 0; i < kSettingsPageCount; ++i) {
    ui::TextStyle title = textStyle(28, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    title.font = ui::Font::Display;
    titles_[i] = add<Label>(i, names[i], title);
    subtitles_[i] = add<Label>(i, subtitles[i], textStyle(14), secondary);
  }

  // ---- Edges
  constexpr int kEdges = static_cast<int>(SettingsPage::Edges);
  padView_ = add<PadView>(kEdges, &state_, [this](Edge e) { select(e); });
  tipsCard_ = add<Card>(kEdges, kGlyphLightbulb, L"How to swipe", L"");
  tipsCard_->alignTop = true;
  tips_ = add<Label>(
      kEdges,
      L"Start inside a shaded strip and slide along the edge. The pointer stays still while you "
      L"do. Swipes into the middle, clicks, taps, palms and two-finger gestures work as usual.",
      wrapped(12), secondary);
  typingCard_ = add<Card>(kEdges, kGlyphKeyboard, L"Ignore swipes right after typing", L"");
  typingCard_->alignTop = true;
  typingGuard_ = add<Segmented>(kEdges, std::vector<std::wstring>{L"Off", L"0.25 s", L"0.5 s", L"1 s"},
                                [this](int i) {
                                  state_.settings.typingGuardSeconds = kTypingGuardChoices[i];
                                  commit();
                                });
  edgeTabs_ = add<Segmented>(kEdges, std::vector<std::wstring>{L"Left", L"Right", L"Top", L"Bottom"},
                             [this](int i) { select(static_cast<Edge>(i)); });
  actionCaption_ = add<Label>(kEdges, L"", textStyle(14, DWRITE_FONT_WEIGHT_SEMI_BOLD));
  std::vector<TileGrid::Item> items;
  for (Action a : kTileOrder) items.push_back({actionGlyph(a), tileLabel(a)});
  actions_ = add<TileGrid>(kEdges, std::move(items), 3, [this](int i) { setAction(kTileOrder[i]); });
  profileButton_ = add<Button>(kEdges, L"All apps", [this] { showProfileMenu(); }, false, kGlyphApps);
  profileButton_->dropdown = true;
  profileButton_->maxTextWidth = 200;
  hint_ = add<Label>(kEdges, L"", wrapped(12), secondary);
  edgeCard_ = add<Card>(kEdges);
  zone_ = add<Slider>(
      kEdges, L"Zone width", kMinZoneMm, kMaxZoneMm, 1,
      [](double v) { return format(L"%.0f mm", v); },
      [this](double v) {
        edge().zoneMm = v;
        commit();
      });
  sensitivity_ = add<Slider>(kEdges, L"", 0, 1, 1, nullptr, [this](double v) {
    (isContinuous(edge().action) ? edge().fullSwipePercent : edge().stepMm) = v;
    commit();
  });
  invertLabel_ = add<Label>(kEdges, L"Reverse direction", textStyle(14));
  invert_ = add<Toggle>(kEdges, [this](bool on) {
    edge().invert = on;
    refresh();
    commit();
  });
  speedLabel_ = add<Label>(kEdges, L"Speed-sensitive", textStyle(14));
  speedDescription_ = add<Label>(kEdges, L"Slow slides make fine changes, quick ones big changes.",
                                 wrapped(12), secondary);
  speed_ = add<Toggle>(kEdges, [this](bool on) {
    edge().speedSensitive = on;
    commit();
  });
  keyForwardLabel_ = add<Label>(kEdges, L"", textStyle(12), secondary);
  keyForward_ = add<ui::KeyField>(kEdges, [this](const std::string& v) {
    edge().keyForward = v;
    commit();
  });
  keyBackwardLabel_ = add<Label>(kEdges, L"", textStyle(12), secondary);
  keyBackward_ = add<ui::KeyField>(kEdges, [this](const std::string& v) {
    edge().keyBackward = v;
    commit();
  });

  // ---- Popup
  constexpr int kPopup = static_cast<int>(SettingsPage::Popup);
  showPopup_ = add<Toggle>(kPopup, [this](bool on) {
    popup().show = on;
    refresh();
    commit();
  });
  preview_ = add<PopupPreview>(kPopup, &state_);
  try_ = add<Button>(kPopup, L"Try it", [this] { startTry(); }, true, kGlyphPlay);
  gallery_ = add<StyleGallery>(kPopup, &state_, [this](PopupStyle style) {
    popup().style = style;
    commit();
  });
  placeCard_ = add<Card>(kPopup);
  positionLabel_ = add<Label>(kPopup, L"Position", textStyle(14, DWRITE_FONT_WEIGHT_SEMI_BOLD));
  picker_ = add<PositionPicker>(kPopup, &state_, [this](PopupPosition where) {
    popup().position = where;
    commit();
  });
  followLabel_ = add<Label>(kPopup, L"Follow the edge", textStyle(14));
  followDescription_ =
      add<Label>(kPopup, L"Show it on the side of the screen that matches the edge you slide on.",
                 wrapped(12), secondary);
  follow_ = add<Toggle>(kPopup, [this](bool on) {
    popup().followEdge = on;
    refresh();
    commit();
  });
  follow_->switchFirst = true;
  popupThemeLabel_ = add<Label>(kPopup, L"Theme", textStyle(14));
  popupTheme_ = add<Segmented>(kPopup, std::vector<std::wstring>{L"Same as app", L"Light", L"Dark"},
                               [this](int i) {
                                 popup().theme = static_cast<Appearance>(i);
                                 refresh();
                                 commit();
                               });
  lookCard_ = add<Card>(kPopup);
  size_ = add<Slider>(
      kPopup, L"Size", kMinPopupSize, kMaxPopupSize, 5, [](double v) { return format(L"%.0f%%", v); },
      [this](double v) {
        popup().sizePercent = v;
        commit();
      });
  opacity_ = add<Slider>(
      kPopup, L"Background opacity", kMinPopupOpacity, kMaxPopupOpacity, 5,
      [](double v) { return format(L"%.0f%%", v); },
      [this](double v) {
        popup().opacityPercent = v;
        commit();
      });
  duration_ = add<Slider>(
      kPopup, L"Stays up for", kMinPopupSeconds, kMaxPopupSeconds, 0.1,
      [](double v) { return format(L"%.1f s", v); },
      [this](double v) {
        popup().hideAfterSeconds = v;
        commit();
      });
  showNumberLabel_ = add<Label>(kPopup, L"Show the number", textStyle(14));
  showNumber_ = add<Toggle>(kPopup, [this](bool on) {
    popup().showValue = on;
    commit();
  });
  colorLabel_ = add<Label>(kPopup, L"Colour", textStyle(14));
  swatches_ = add<ui::Swatches>(
      kPopup,
      std::vector<uint32_t>{0x0078D4, 0x8764B8, 0xE3008C, 0xF7630C, 0x10893E, 0x00B7C3},
      [this](bool system, uint32_t rgb) {
        popup().systemAccent = system;
        if (!system) popup().accent = rgb;
        commit();
      },
      [this](uint32_t& rgb) { return pickColor(rgb); });

  // ---- General
  constexpr int kGeneral = static_cast<int>(SettingsPage::General);
  const wchar_t* sectionNames[std::size(sections_)] = {L"Appearance", L"Startup", L"Settings"};
  for (size_t i = 0; i < std::size(sections_); ++i)
    sections_[i] = add<Label>(kGeneral, sectionNames[i], textStyle(14, DWRITE_FONT_WEIGHT_SEMI_BOLD));
  themeCard_ = add<Card>(kGeneral, kGlyphPalette, L"App theme",
                         L"Light, dark, or whatever Windows uses for apps.");
  appTheme_ = add<Segmented>(kGeneral, std::vector<std::wstring>{L"Windows", L"Light", L"Dark"},
                             [this](int i) {
                               state_.settings.theme = static_cast<Appearance>(i);
                               applyTheme();
                               commit();
                             });
  autostartCard_ = add<Card>(kGeneral, kGlyphPower, L"Start with Windows",
                             L"Runs quietly in the notification area after you sign in.");
  autostart_ = add<Toggle>(kGeneral, [this](bool on) {
    if (!hooks_.setAutostart || !hooks_.setAutostart(on)) {
      MessageBoxW(hwnd_, L"Windows didn't let touchi change its startup setting.",
                  L"touchi", MB_OK | MB_ICONWARNING);
      autostart_->set(hooks_.autostartEnabled && hooks_.autostartEnabled());
    }
  });
  adminCard_ = add<Card>(kGeneral, kGlyphShield, L"Work in apps running as administrator", L"");
  admin_ = add<Toggle>(kGeneral, [this](bool on) {
    if (hooks_.setRunAsAdmin && hooks_.setRunAsAdmin(on)) state_.settings.runAsAdmin = on;
    refresh();  // puts the switch back if it didn't happen
  });
  fileCard_ = add<Card>(kGeneral, kGlyphFolder, L"Settings file", L"");
  openFolder_ = add<Button>(kGeneral, L"Show in folder", [this] {
    if (hooks_.openSettingsFolder) hooks_.openSettingsFolder();
  });
  resetCard_ = add<Card>(kGeneral, kGlyphUndo, L"Restore defaults", L"");
  reset_ = add<Button>(kGeneral, L"Restore\u2026", [this] {
    confirmingReset_ = true;
    refresh();
    layout();
    setFocus(resetCancel_);
  });
  resetCancel_ = add<Button>(kGeneral, L"Cancel", [this] {
    confirmingReset_ = false;
    refresh();
    layout();
    setFocus(reset_);
  });
  resetConfirm_ = add<Button>(kGeneral, L"Restore", [this] {
    Settings defaults = Settings::defaults();
    defaults.enabled = state_.settings.enabled;
    defaults.theme = state_.settings.theme;
    defaults.runAsAdmin = state_.settings.runAsAdmin;
    state_.settings = defaults;
    confirmingReset_ = false;
    applyTheme();
    refresh();
    layout();
    setFocus(reset_);
    commit();
  }, true);

  // ---- About
  constexpr int kAbout = static_cast<int>(SettingsPage::About);
  aboutCard_ = add<Card>(kAbout);
  aboutBadge_ = add<AppBadge>(kAbout);
  aboutName_ = add<Label>(kAbout, L"touchi", textStyle(20, DWRITE_FONT_WEIGHT_SEMI_BOLD));
  aboutVersion_ = add<Label>(kAbout, L"Version " TOUCHI_VERSION, textStyle(13), secondary);
  aboutTagline_ = add<Label>(kAbout, L"Edge gestures for any Windows precision touchpad.",
                             textStyle(13), secondary);
  padCard_ = add<Card>(kAbout, kGlyphTouchpad, L"", L"");
  elevationCard_ = add<Card>(kAbout, kGlyphShield, L"", L"");
  howCard_ = add<Card>(kAbout, kGlyphInfo, L"How it works", L"");
  howText_ = add<Label>(
      kAbout,
      L"Each edge of the touchpad has a thin strip along it. Put one finger down inside a strip "
      L"and slide along the edge to use that edge's action. While you slide, the pointer stays "
      L"where it is. If the finger heads into the middle of the touchpad instead, it's an ordinary "
      L"pointer move and nothing is lost. Clicks, taps and gestures with two or more fingers are "
      L"left alone.\n\nPalms, and a thumb resting on the touchpad, are ignored. Apps can have "
      L"edges of their own: choose one with the button at the top of the Edges page.\n\nEdge "
      L"gestures need a Windows precision touchpad, which nearly every laptop from the last "
      L"several years has.",
      wrapped(13), secondary);
}

// ------------------------------------------------------------------ layout

void SettingsWindow::layout() {
  // Sidebar
  badge_->rect = {18, 18, 34, 34};
  tagline_->rect = {62, 38, kSidebar - 74, 18};
  for (int i = 0; i < kSettingsPageCount; ++i) nav_[i]->rect = {10, 76 + i * 40.0f, kSidebar - 20, 36};
  navIndicator_->rect = {10, 0, 3, 0};
  static_cast<NavIndicator*>(navIndicator_)->moveTo(nav_[static_cast<int>(page_)]->rect.cy(), false);
  masterCard_->rect = {12, clientH_ - 70, kSidebar - 24, 56};
  master_->rect = {masterCard_->rect.right() - 62, masterCard_->rect.cy() - 16, 48, 32};
  masterCard_->textRight = master_->rect.x - 8;

  // Content
  const float x0 = kSidebar + 28;
  const float cw = std::max(400.0f, clientW_ - x0 - 32);
  for (int i = 0; i < kSettingsPageCount; ++i) {
    titles_[i]->rect = {x0, 22, cw, 42};
    subtitles_[i]->rect = {x0, 66, cw, 20};
  }
  layoutEdges(x0, cw);
  layoutPopup(x0, cw);
  layoutGeneral(x0, cw);
  layoutAbout(x0, cw);

  contentH_ = 0;
  for (const auto& w : widgets_)
    if (w->visible && w->page == static_cast<int>(page_))
      contentH_ = std::max(contentH_, w->rect.bottom());
  contentH_ += 16;
  scrollBy(0);  // clamp
  invalidate();
}

void SettingsWindow::layoutEdges(float x0, float cw) {
  const float left = 336, gap = 26;
  const float rx = x0 + left + gap, rw = cw - left - gap;
  // Which app's edges these are, at the right of the page title.
  const float profileTextW = std::min(
      profileButton_->maxTextWidth, ui::measureText(profileButton_->text, textStyle(14), 1000).width);
  const float profileW = std::ceil(profileTextW) + 12 + 24 + 36;
  profileButton_->rect = {x0 + cw - profileW, 30, profileW, 34};
  padView_->rect = {x0, kContentTop, left, 284};
  const float tipsTop = padView_->rect.bottom() + 12;
  const float tipsW = left - 58 - 18;  // lined up with the card's title, after its icon
  const float tipsH = ui::measureText(tips_->text, tips_->style, tipsW).height;
  tipsCard_->rect = {x0, tipsTop, left, tipsH + 62};
  tips_->rect = {x0 + 58, tipsTop + 42, tipsW, tipsH + 2};
  const float typingTop = tipsCard_->rect.bottom() + 12;
  typingCard_->rect = {x0, typingTop, left, 94};
  typingGuard_->rect = {x0 + 58, typingTop + 44, left - 58 - 18, 32};

  float y = kContentTop;
  edgeTabs_->rect = {rx, y, rw, 36};
  y += 52;
  actionCaption_->rect = {rx, y, rw, 20};
  y += 28;
  actions_->rect = {rx, y, rw, actions_->heightFor(rw)};
  y += actions_->rect.h + 12;

  const EdgeSettings& e = edge();
  const bool none = e.action == Action::None, keys = e.action == Action::Keys;
  hint_->visible = !hint_->text.empty();
  if (hint_->visible) {
    const float h = ui::measureText(hint_->text, hint_->style, rw).height;
    hint_->rect = {rx, y, rw, h + 2};
    y += h + 14;
  }
  for (ui::Widget* w : {static_cast<ui::Widget*>(edgeCard_), static_cast<ui::Widget*>(zone_),
                        static_cast<ui::Widget*>(sensitivity_), static_cast<ui::Widget*>(invertLabel_),
                        static_cast<ui::Widget*>(invert_), static_cast<ui::Widget*>(speedLabel_),
                        static_cast<ui::Widget*>(speedDescription_), static_cast<ui::Widget*>(speed_)})
    w->visible = !none;
  for (ui::Widget* w : {static_cast<ui::Widget*>(keyForwardLabel_),
                        static_cast<ui::Widget*>(keyForward_),
                        static_cast<ui::Widget*>(keyBackwardLabel_),
                        static_cast<ui::Widget*>(keyBackward_)})
    w->visible = keys;
  if (none) return;

  const float cardTop = y;
  const float ix = rx + 16, iw = rw - 32;
  y += 12;
  zone_->rect = {ix, y, iw, 48};
  y += 54;
  sensitivity_->rect = {ix, y, iw, 48};
  y += 56;
  invertLabel_->rect = {ix, y, iw - 120, 32};
  invert_->rect = {ix + iw - 110, y, 110, 32};
  y += 40;
  speedLabel_->rect = {ix, y, iw - 120, 22};
  speed_->rect = {ix + iw - 110, y + 4, 110, 32};
  const float speedTextH = ui::measureText(speedDescription_->text, speedDescription_->style, iw - 120).height;
  speedDescription_->rect = {ix, y + 22, iw - 120, speedTextH + 2};
  y += std::max(40.0f, 26 + speedTextH) + 6;
  if (keys) {
    const float half = (iw - 12) / 2;
    keyForwardLabel_->rect = {ix, y, half, 18};
    keyBackwardLabel_->rect = {ix + half + 12, y, half, 18};
    y += 22;
    keyForward_->rect = {ix, y, half, 34};
    keyBackward_->rect = {ix + half + 12, y, half, 34};
    y += 46;
  }
  edgeCard_->rect = {rx, cardTop, rw, y - cardTop + 2};
}

void SettingsWindow::layoutPopup(float x0, float cw) {
  showPopup_->rect = {x0 + cw - 110, 28, 110, 32};

  const float previewW = 352;
  const float aspect = static_cast<float>(state_.screen.bottom - state_.screen.top) /
                       std::max(1L, state_.screen.right - state_.screen.left);
  const float previewH = std::clamp(previewW * aspect, 180.0f, 220.0f);
  preview_->rect = {x0, kContentTop, previewW, previewH};
  try_->rect = {x0 + previewW - 98, kContentTop + 10, 88, 30};
  gallery_->rect = {x0 + previewW + 18, kContentTop, cw - previewW - 18, previewH};

  const float top = kContentTop + previewH + 18;
  const float colW = (cw - 18) / 2;
  // Left card: where and how it shows.
  const float lx = x0 + 16, lw = colW - 32;
  float y = top + 14;
  positionLabel_->rect = {lx, y, lw, 20};
  y += 28;
  picker_->rect = {lx, y, 148, 96};
  const float fx = lx + 166, fw = lw - 166;
  followLabel_->rect = {fx, y - 2, fw, 20};
  const float descH = ui::measureText(followDescription_->text, followDescription_->style, fw).height;
  followDescription_->rect = {fx, y + 20, fw, descH + 2};
  follow_->rect = {fx, y + 26 + descH, fw, 32};
  y += 112;
  popupThemeLabel_->rect = {lx, y, lw, 20};
  y += 26;
  popupTheme_->rect = {lx, y, lw, 34};
  y += 46;
  showNumberLabel_->rect = {lx, y, lw - 120, 32};
  showNumber_->rect = {lx + lw - 110, y, 110, 32};
  y += 44;
  placeCard_->rect = {x0, top, colW, y - top};

  // Right card: how it looks.
  const float rx = x0 + colW + 18 + 16, rw = colW - 32;
  float ry = top + 14;
  size_->rect = {rx, ry, rw, 48};
  ry += 60;
  opacity_->rect = {rx, ry, rw, 48};
  ry += 60;
  duration_->rect = {rx, ry, rw, 48};
  ry += 62;
  colorLabel_->rect = {rx, ry, rw, 20};
  ry += 26;
  swatches_->rect = {rx + 3, ry, rw - 3, 32};
  ry += 44;
  const float bottom = std::max(y, ry);
  placeCard_->rect.h = bottom - top;
  lookCard_->rect = {x0 + colW + 18, top, colW, bottom - top};
}

void SettingsWindow::layoutGeneral(float x0, float cw) {
  float y = kContentTop;
  const float right = x0 + cw - 18;
  auto section = [&](ui::Label* label) {
    if (y > kContentTop) y += 14;  // after the cards above
    label->rect = {x0 + 2, y, cw, 20};
    y += 28;
  };
  auto row = [&](ui::Card* card, float h) {
    card->rect = {x0, y, cw, h};
    y += h + 4;
    return card->rect;
  };
  section(sections_[0]);
  Rect r = row(themeCard_, 72);
  appTheme_->rect = {right - 270, r.cy() - 17, 270, 34};
  themeCard_->textRight = appTheme_->rect.x - 24;

  section(sections_[1]);
  r = row(autostartCard_, 72);
  autostart_->rect = {right - 100, r.cy() - 16, 100, 32};
  autostartCard_->textRight = autostart_->rect.x - 24;

  r = row(adminCard_, 88);
  admin_->rect = {right - 100, r.cy() - 16, 100, 32};
  adminCard_->textRight = admin_->rect.x - 24;

  section(sections_[2]);
  r = row(fileCard_, 72);
  openFolder_->rect = {right - 140, r.cy() - 16, 140, 32};
  fileCard_->textRight = openFolder_->rect.x - 24;

  r = row(resetCard_, 72);
  reset_->visible = !confirmingReset_;
  resetCancel_->visible = resetConfirm_->visible = confirmingReset_;
  reset_->rect = {right - 120, r.cy() - 16, 120, 32};
  resetConfirm_->rect = {right - 100, r.cy() - 16, 100, 32};
  resetCancel_->rect = {resetConfirm_->rect.x - 108, r.cy() - 16, 100, 32};
  resetCard_->textRight = (confirmingReset_ ? resetCancel_->rect.x : reset_->rect.x) - 24;
}

void SettingsWindow::layoutAbout(float x0, float cw) {
  float y = kContentTop - 40;
  aboutCard_->rect = {x0, y, cw, 112};
  aboutBadge_->rect = {x0 + 24, y + 24, 64, 64};
  aboutName_->rect = {x0 + 108, y + 22, cw - 130, 30};
  aboutVersion_->rect = {x0 + 108, y + 52, cw - 130, 20};
  aboutTagline_->rect = {x0 + 108, y + 72, cw - 130, 20};
  y += 112 + 6;
  padCard_->rect = {x0, y, cw, 72};
  y += 72 + 6;
  elevationCard_->rect = {x0, y, cw, 72};
  y += 72 + 6;
  const float textW = cw - 58 - 18;
  const float textH = ui::measureText(howText_->text, howText_->style, textW).height;
  howCard_->rect = {x0, y, cw, textH + 66};
  howCard_->alignTop = true;
  howText_->rect = {x0 + 58, y + 44, textW, textH + 4};
}

// ------------------------------------------------------------------ state -> widgets

void SettingsWindow::refresh() {
  const Settings& s = state_.settings;
  const PadInfo& pad = state_.pad;

  master_->set(s.enabled);
  tagline_->text = pad.present ? L"Touchpad edge gestures" : L"No touchpad found";
  for (int i = 0; i < kSettingsPageCount; ++i) nav_[i]->selected = static_cast<int>(page_) == i;

  // Edges
  const EdgeSettings& e = edge();
  edgeTabs_->selected = static_cast<int>(state_.selected);
  actions_->selected = tileFor(e.action);
  if (state_.profile >= static_cast<int>(s.apps.size())) state_.profile = -1;
  const AppProfile* app = state_.profile >= 0 ? &s.apps[state_.profile] : nullptr;
  const std::wstring appName = app ? widen(app->name) : L"";
  profileButton_->text = app ? appName : L"All apps";
  subtitles_[static_cast<int>(SettingsPage::Edges)]->text =
      app ? L"What sliding along each edge does while " + appName + L" is in front."
          : L"Choose what sliding along each edge of the touchpad does.";
  speed_->set(e.speedSensitive);
  actionCaption_->text = std::wstring(L"Sliding along the ") + edgeWord(state_.selected) + L" edge";
  hint_->text = hintFor(state_.selected, e);
  zone_->set(e.zoneMm);
  if (isContinuous(e.action)) {
    sensitivity_->title = L"Change for a full-length swipe";
    sensitivity_->min = kMinSwipePercent;
    sensitivity_->max = kMaxSwipePercent;
    sensitivity_->step = 5;
    sensitivity_->format = [](double v) { return format(L"%.0f%%", v); };
    sensitivity_->set(e.fullSwipePercent);
  } else {
    sensitivity_->title =
        isSmooth(e.action) ? L"Slide distance per scroll notch" : L"Slide distance per step";
    sensitivity_->min = kMinStepMm;
    sensitivity_->max = kMaxStepMm;
    sensitivity_->step = 1;
    sensitivity_->format = [](double v) { return format(L"%.0f mm", v); };
    sensitivity_->set(e.stepMm);
  }
  invert_->set(e.invert);
  int nearest = 0;
  for (int i = 0; i < static_cast<int>(std::size(kTypingGuardChoices)); ++i)
    if (std::fabs(kTypingGuardChoices[i] - s.typingGuardSeconds) <
        std::fabs(kTypingGuardChoices[nearest] - s.typingGuardSeconds))
      nearest = i;
  typingGuard_->selected = nearest;
  auto [fwd, back] = directions(state_.selected, e.invert);
  keyForwardLabel_->text = std::wstring(L"Sliding ") + fwd + L" presses";
  keyBackwardLabel_->text = std::wstring(L"Sliding ") + back + L" presses";
  keyForward_->value = e.keyForward;
  keyBackward_->value = e.keyBackward;

  // Popup
  const PopupSettings& p = s.popup;
  showPopup_->set(p.show);
  try_->enabled = p.show;
  follow_->set(p.followEdge);
  picker_->enabled = !p.followEdge;
  popupTheme_->selected = static_cast<int>(p.theme);
  size_->set(p.sizePercent);
  opacity_->set(p.opacityPercent);
  duration_->set(p.hideAfterSeconds);
  showNumber_->set(p.showValue);
  swatches_->system = p.systemAccent;
  swatches_->rgb = p.accent;
  swatches_->systemAccent = Color::ref(accentColor(popupLook(p, state_.appDark).dark));

  // General
  appTheme_->selected = static_cast<int>(s.theme);
  admin_->set(s.runAsAdmin);
  const bool elevated = isElevated();
  if (s.runAsAdmin && !elevated)
    adminCard_->description =
        L"On, but Windows wasn't asked yet or said no, so it's running without admin rights. "
        L"Turn it off and on again to retry.";
  else if (!s.runAsAdmin && elevated)
    adminCard_->description =
        L"Off. touchi is still running as administrator until it next starts.";
  else
    adminCard_->description =
        L"Windows blocks key presses sent to apps that run as administrator. With this on, "
        L"touchi runs as administrator too; Windows asks you once.";
  fileCard_->description = settingsFile_.wstring();
  resetCard_->description =
      confirmingReset_
          ? L"Every edge and the popup go back to how they started. This can't be undone."
          : L"Put every edge and the popup back the way they started.";

  // About
  padCard_->title = pad.present ? pad.name : L"No precision touchpad found";
  if (pad.present) {
    wchar_t details[160];
    std::swprintf(details, 160, L"%.1f \u00D7 %.1f mm, %ls", pad.size.width, pad.size.height,
                  pad.sizeMeasured ? L"as reported by the touchpad"
                                   : L"estimated because the touchpad doesn't report its size");
    padCard_->description = details;
  } else {
    padCard_->description =
        L"Edge gestures start working as soon as a precision touchpad is connected.";
  }
  elevationCard_->title = elevated ? L"Running as administrator" : L"Running as a standard user";
  elevationCard_->description =
      elevated ? L"Gestures reach every app, including ones running as administrator."
               : L"Gestures that press keys don't reach apps running as administrator.";
  invalidate();
}

void SettingsWindow::applyTheme() {
  state_.appDark = appUsesDarkTheme(state_.settings.theme);
  palette_ = ui::makePalette(state_.appDark);
  if (hwnd_) mica_ = applyWindowTheme(hwnd_, state_.appDark, true);
  if (swatches_)
    swatches_->systemAccent =
        Color::ref(accentColor(popupLook(state_.settings.popup, state_.appDark).dark));
  invalidate();
}

void SettingsWindow::commit() {
  if (hooks_.changed) hooks_.changed(state_.settings);
  invalidate();
}

void SettingsWindow::select(Edge edge) {
  if (edge == state_.selected) return;
  state_.selected = edge;
  refresh();
  layout();
}

void SettingsWindow::setAction(Action action) {
  EdgeSettings& e = edge();
  if (e.action == action) return;
  e.action = action;
  if (!isContinuous(action) && action != Action::None) e.stepMm = defaultStepMm(action);
  refresh();
  layout();
  commit();
}

void SettingsWindow::startTry() {
  tryStep_ = 0;
  SetTimer(hwnd_, kTryTimer, 30, nullptr);
  tryTick();
}

void SettingsWindow::tryTick() {
  if (tryStep_ < 0) return;
  // The level glides up and back a little, as if someone were sliding.
  const double t = static_cast<double>(tryStep_) / kTrySteps;
  OsdInfo info = sampleInfo(popup());
  info.level = 0.3 + 0.4 * std::sin(t * 3.14159265);
  if (hooks_.previewPopup) hooks_.previewPopup(info);
  if (++tryStep_ > kTrySteps) {
    tryStep_ = -1;
    KillTimer(hwnd_, kTryTimer);
  }
}

void SettingsWindow::setProfile(int index) {
  state_.profile = index;
  refresh();
  layout();
}

void SettingsWindow::addProfile(const std::wstring& exePath) {
  std::vector<AppProfile>& apps = state_.settings.apps;
  const std::string exe = exeKey(narrow(exePath));
  if (exe.empty()) return;
  for (size_t i = 0; i < apps.size(); ++i) {
    if (apps[i].exe == exe) {  // already there: just show it
      setProfile(static_cast<int>(i));
      return;
    }
  }
  if (apps.size() >= kMaxAppProfiles) return;
  AppProfile app;
  app.exe = exe;
  app.name = narrow(programName(exePath));
  app.edges = state_.settings.edges;  // starts out like every other app
  apps.push_back(std::move(app));
  setProfile(static_cast<int>(apps.size()) - 1);
  commit();
}

// Lists the app profiles, offers the apps that are open to add one, and
// removes the one shown.
void SettingsWindow::showProfileMenu() {
  enum : UINT { kAll = 1, kBrowse, kRemove, kAllOff, kFirstProfile = 100, kFirstRunning = 1000 };
  constexpr size_t kMostRunning = 40;
  const Settings& s = state_.settings;
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | (state_.profile < 0 ? MF_CHECKED : 0), kAll, L"All apps");
  for (size_t i = 0; i < s.apps.size(); ++i)
    AppendMenuW(menu, MF_STRING | (state_.profile == static_cast<int>(i) ? MF_CHECKED : 0),
                kFirstProfile + i, widen(s.apps[i].name).c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

  HMENU add = CreatePopupMenu();
  const std::vector<RunningApp> running = runningApps();
  bool listed = false;
  for (size_t i = 0; i < running.size() && i < kMostRunning; ++i) {
    if (s.findApp(narrow(running[i].path))) continue;
    AppendMenuW(add, MF_STRING, kFirstRunning + i, running[i].name.c_str());
    listed = true;
  }
  if (listed) AppendMenuW(add, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(add, MF_STRING, kBrowse, L"Browse for a program\u2026");
  const bool full = s.apps.size() >= kMaxAppProfiles;
  AppendMenuW(menu, MF_POPUP | (full ? MF_GRAYED : 0), reinterpret_cast<UINT_PTR>(add),
              L"Use different actions in an app");
  if (state_.profile >= 0) {
    const std::wstring name = widen(s.apps[state_.profile].name);
    // For games and the like: one click and touchi keeps out of the way there.
    bool anyOn = false;
    for (const EdgeSettings& e : s.apps[state_.profile].edges) anyOn = anyOn || e.action != Action::None;
    const std::wstring off = L"Turn every edge off in " + name;
    AppendMenuW(menu, MF_STRING | (anyOn ? 0 : MF_GRAYED), kAllOff, off.c_str());
    const std::wstring remove = L"Remove the settings for " + name;
    AppendMenuW(menu, MF_STRING, kRemove, remove.c_str());
  }

  const float scale = dpi_ / 96.0f;
  POINT at{static_cast<LONG>(profileButton_->rect.right() * scale),
           static_cast<LONG>((profileButton_->rect.bottom() + 4 - scrollY_) * scale)};
  ClientToScreen(hwnd_, &at);
  const UINT command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTALIGN | TPM_TOPALIGN,
                                        at.x, at.y, hwnd_, nullptr);
  DestroyMenu(menu);  // and the submenu with it

  if (command == kAll) {
    setProfile(-1);
  } else if (command >= kFirstProfile && command < kFirstProfile + s.apps.size()) {
    setProfile(static_cast<int>(command - kFirstProfile));
  } else if (command >= kFirstRunning && command < kFirstRunning + running.size()) {
    addProfile(running[command - kFirstRunning].path);
  } else if (command == kBrowse) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Programs (*.exe)\0*.exe\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Choose a program";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) addProfile(file);
  } else if (command == kAllOff && state_.profile >= 0) {
    for (EdgeSettings& e : state_.settings.apps[state_.profile].edges) e.action = Action::None;
    refresh();
    layout();
    commit();
  } else if (command == kRemove && state_.profile >= 0) {
    state_.settings.apps.erase(state_.settings.apps.begin() + state_.profile);
    setProfile(-1);
    commit();
  }
}

bool SettingsWindow::pickColor(uint32_t& rgb) {
  static COLORREF custom[16] = {};
  CHOOSECOLORW cc{};
  cc.lStructSize = sizeof cc;
  cc.hwndOwner = hwnd_;
  cc.rgbResult = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
  cc.lpCustColors = custom;
  cc.Flags = CC_FULLOPEN | CC_RGBINIT | CC_ANYCOLOR;
  if (!ChooseColorW(&cc)) return false;
  rgb = static_cast<uint32_t>(GetRValue(cc.rgbResult)) << 16 |
        static_cast<uint32_t>(GetGValue(cc.rgbResult)) << 8 | GetBValue(cc.rgbResult);
  return true;
}

// ------------------------------------------------------------------ ui::Host

void SettingsWindow::invalidate() {
  if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::animate() {
  if (hwnd_) SetTimer(hwnd_, kAnimTimer, 15, nullptr);
}

bool SettingsWindow::hasFocus(const ui::Widget* w) const { return focusVisible_ && w == focus_; }

void SettingsWindow::scrollIntoView(const ui::Widget* w) {
  if (!w || w->page < 0) return;
  if (w->rect.y - 12 < scrollY_) scrollBy(w->rect.y - 12 - scrollY_);
  else if (w->rect.bottom() + 12 > scrollY_ + clientH_) scrollBy(w->rect.bottom() + 12 - scrollY_ - clientH_);
}

// ------------------------------------------------------------------ input

bool SettingsWindow::onPage(const ui::Widget* w) const {
  return w->visible && (w->page < 0 || w->page == static_cast<int>(page_));
}

void SettingsWindow::toLocal(const ui::Widget* w, float& x, float& y) const {
  (void)x;
  if (w->page >= 0) y += scrollY_;
}

ui::Widget* SettingsWindow::hitTest(float x, float y) const {
  for (auto it = widgets_.rbegin(); it != widgets_.rend(); ++it) {
    const ui::Widget* w = it->get();
    if (!onPage(w) || !w->interactive() || !w->enabled) continue;
    if (w->page >= 0 && x < kSidebar) continue;
    float lx = x, ly = y;
    toLocal(w, lx, ly);
    if (w->hit(lx, ly)) return it->get();
  }
  return nullptr;
}

void SettingsWindow::updateHover(float x, float y) {
  ui::Widget* w = hitTest(x, y);
  if (w != hover_) {
    if (hover_) hover_->onLeave();
    hover_ = w;
    invalidate();
  }
  if (hover_) {
    toLocal(hover_, x, y);
    hover_->onHover(x, y);
  }
}

void SettingsWindow::setFocus(ui::Widget* w) {
  if (w == focus_) return;
  ui::Widget* old = focus_;
  focus_ = w;
  if (old) old->onFocus(false);
  if (focus_) {
    focus_->onFocus(true);
    if (focusVisible_) scrollIntoView(focus_);
  }
  invalidate();
}

void SettingsWindow::moveFocus(bool forward) {
  std::vector<ui::Widget*> order;
  for (const auto& w : widgets_)
    if (onPage(w.get()) && w->focusable() && w->enabled) order.push_back(w.get());
  if (order.empty()) return;
  auto it = std::find(order.begin(), order.end(), focus_);
  size_t i;
  if (it == order.end()) i = forward ? 0 : order.size() - 1;
  else i = (static_cast<size_t>(it - order.begin()) + (forward ? 1 : order.size() - 1)) % order.size();
  setFocus(order[i]);
  scrollIntoView(order[i]);
}

void SettingsWindow::scrollBy(float dy) {
  const float maxScroll = std::max(0.0f, contentH_ - clientH_);
  const float next = std::clamp(scrollY_ + dy, 0.0f, maxScroll);
  if (next != scrollY_) {
    scrollY_ = next;
    invalidate();
  }
}

// ------------------------------------------------------------------ painting

bool SettingsWindow::ensureTarget() {
  if (target_) return true;
  RECT rc{};
  GetClientRect(hwnd_, &rc);
  const auto props = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_DEFAULT,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
      static_cast<float>(dpi_), static_cast<float>(dpi_));
  const auto hwndProps = D2D1::HwndRenderTargetProperties(
      hwnd_, D2D1::SizeU(std::max(1L, rc.right), std::max(1L, rc.bottom)),
      D2D1_PRESENT_OPTIONS_IMMEDIATELY);
  if (FAILED(ui::d2dFactory()->CreateHwndRenderTarget(props, hwndProps, target_.put()))) return false;
  target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  return true;
}

void SettingsWindow::resizeTarget() {
  if (!target_) return;
  RECT rc{};
  GetClientRect(hwnd_, &rc);
  target_->Resize(D2D1::SizeU(std::max(1L, rc.right), std::max(1L, rc.bottom)));
}

void SettingsWindow::paint() {
  if (!ensureTarget()) return;
  if (render(target_.get(), mica_) == D2DERR_RECREATE_TARGET) target_.reset();
  const ULONGLONG now = GetTickCount64();
  bool animating = now - pageShownAt_ < kPageAnimMs;
  for (const auto& w : widgets_)
    if (onPage(w.get()) && w->animating(now)) animating = true;
  if (!animating) KillTimer(hwnd_, kAnimTimer);
}

HRESULT SettingsWindow::render(ID2D1RenderTarget* target, bool transparent) {
  target->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
  target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  target->BeginDraw();
  target->SetTransform(D2D1::IdentityMatrix());
  const ULONGLONG now = GetTickCount64();
  {
    ui::Canvas c(target);
    c.clear(transparent ? Color{0, 0, 0, 0} : palette_.window);
    auto paintWidget = [&](ui::Widget* w) {
      ui::PaintState s{palette_};
      s.hovered = w == hover_;
      s.pressed = w == pressed_;
      s.focused = hasFocus(w);
      s.now = now;
      w->paint(c, s);
    };
    for (const auto& w : widgets_)
      if (w->page < 0 && w->visible) paintWidget(w.get());

    // The page, fading in and rising into place for a moment after it's switched to.
    const float shown = now - pageShownAt_ < kPageAnimMs
                            ? easeOut(static_cast<float>(now - pageShownAt_) / kPageAnimMs)
                            : 1.0f;
    const Rect content{kSidebar, 0, clientW_ - kSidebar, clientH_};
    if (shown < 1) c.pushRoundClip(content, 0, shown);
    else c.pushClip(content);
    c.setTransform(D2D1::Matrix3x2F::Translation(0, -scrollY_ + (1 - shown) * kPageRise));
    for (const auto& w : widgets_)
      if (w->page == static_cast<int>(page_) && w->visible) paintWidget(w.get());
    c.setTransform(D2D1::IdentityMatrix());
    if (shown < 1) c.popLayer();
    else c.popClip();

    if (contentH_ > clientH_) {  // a thin indicator of where in the page we are
      const float track = clientH_ - 16;
      const float thumb = std::max(40.0f, track * clientH_ / contentH_);
      const float y = 8 + (track - thumb) * scrollY_ / (contentH_ - clientH_);
      c.fillRound({clientW_ - 7, y, 3, thumb}, 1.5f, palette_.text3);
    }
  }
  return target->EndDraw();
}

bool SettingsWindow::snapshot(const std::wstring& pngPath) {
  if (!hwnd_) return false;
  RECT rc{};
  GetClientRect(hwnd_, &rc);
  return ui::renderToPng(pngPath, rc.right, rc.bottom, static_cast<float>(dpi_),
                         [this](ID2D1RenderTarget* t) { render(t, false); });
}

void SettingsWindow::click(float x, float y) {
  if (!hwnd_) return;
  const LPARAM at = MAKELPARAM(static_cast<int>(x * dpi_ / 96), static_cast<int>(y * dpi_ / 96));
  SendMessageW(hwnd_, WM_MOUSEMOVE, 0, at);
  SendMessageW(hwnd_, WM_LBUTTONDOWN, MK_LBUTTON, at);
  SendMessageW(hwnd_, WM_LBUTTONUP, 0, at);
}

// ------------------------------------------------------------------ window procedure

LRESULT CALLBACK SettingsWindow::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
    auto* self = static_cast<SettingsWindow*>(cs->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->handle(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsWindow::handle(UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd_, &ps);
      paint();
      EndPaint(hwnd_, &ps);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;

    case WM_SIZE: {
      resizeTarget();
      clientW_ = dip(LOWORD(lParam));
      clientH_ = dip(HIWORD(lParam));
      if (!widgets_.empty()) layout();
      return 0;
    }

    case WM_DPICHANGED: {
      dpi_ = HIWORD(wParam);
      const RECT* r = reinterpret_cast<const RECT*>(lParam);
      SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }

    case WM_MOUSEMOVE: {
      const float x = dip(GET_X_LPARAM(lParam)), y = dip(GET_Y_LPARAM(lParam));
      if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, hwnd_, 0};
        trackingMouse_ = TrackMouseEvent(&tme) != FALSE;
      }
      if (pressed_) {
        float lx = x, ly = y;
        toLocal(pressed_, lx, ly);
        pressed_->onDrag(lx, ly);
      } else {
        updateHover(x, y);
      }
      return 0;
    }

    case WM_MOUSELEAVE:
      trackingMouse_ = false;
      if (hover_ && !pressed_) {
        hover_->onLeave();
        hover_ = nullptr;
        invalidate();
      }
      return 0;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
      const float x = dip(GET_X_LPARAM(lParam)), y = dip(GET_Y_LPARAM(lParam));
      focusVisible_ = false;
      ui::Widget* w = hitTest(x, y);
      if (!w) {
        setFocus(nullptr);
        return 0;
      }
      pressed_ = w;
      SetCapture(hwnd_);
      if (w->focusable()) setFocus(w);
      float lx = x, ly = y;
      toLocal(w, lx, ly);
      w->onPress(lx, ly);
      invalidate();
      return 0;
    }

    case WM_LBUTTONUP: {
      if (!pressed_) return 0;
      const float x = dip(GET_X_LPARAM(lParam)), y = dip(GET_Y_LPARAM(lParam));
      ui::Widget* w = pressed_;
      const bool inside = hitTest(x, y) == w;
      pressed_ = nullptr;
      ReleaseCapture();
      float lx = x, ly = y;
      toLocal(w, lx, ly);
      w->onRelease(lx, ly, inside);
      invalidate();
      return 0;
    }

    case WM_CAPTURECHANGED:
      if (pressed_ && reinterpret_cast<HWND>(lParam) != hwnd_) {
        ui::Widget* w = pressed_;
        pressed_ = nullptr;
        w->onRelease(-1e6f, -1e6f, false);
        invalidate();
      }
      return 0;

    case WM_MOUSEWHEEL:
      scrollBy(-static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA * 60);
      return 0;

    case WM_SETCURSOR:
      if (LOWORD(lParam) == HTCLIENT) {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
      }
      break;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
      const UINT vk = static_cast<UINT>(wParam);
      const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
      if (focus_ && focus_->wantsAllKeys()) {
        if (focus_->onKey(vk)) return 0;
      } else if (msg == WM_SYSKEYDOWN) {
        break;  // Alt+F4, Alt+Space and friends
      }
      if (vk == VK_TAB && ctrl) {
        const int next = (static_cast<int>(page_) + (shift ? kSettingsPageCount - 1 : 1)) %
                         kSettingsPageCount;
        showPage(static_cast<SettingsPage>(next));
        return 0;
      }
      if (vk == VK_TAB) {
        focusVisible_ = true;
        moveFocus(!shift);
        return 0;
      }
      if (vk == VK_ESCAPE) {
        if (focus_ && focus_->wantsAllKeys()) setFocus(nullptr);
        else close();
        return 0;
      }
      if (focus_ && focus_->onKey(vk)) {
        focusVisible_ = true;
        if (focus_) scrollIntoView(focus_);
        invalidate();
      }
      return 0;
    }

    case WM_KEYUP:
    case WM_SYSKEYUP:
      if (focus_ && focus_->wantsAllKeys()) {
        focus_->onKeyUp(static_cast<UINT>(wParam));
        return 0;  // keeps a lone Alt from opening the window menu
      }
      break;

    case WM_SYSCHAR:
      if (focus_ && focus_->wantsAllKeys()) return 0;
      break;

    case WM_CHAR:
      return 0;

    case WM_KILLFOCUS:
      if (focus_ && focus_->wantsAllKeys()) setFocus(nullptr);
      return 0;

    case WM_TIMER:
      if (wParam == kAnimTimer) invalidate();
      if (wParam == kTryTimer) tryTick();
      return 0;

    case WM_SETTINGCHANGE:
      if (lParam && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
        applyTheme();
        refresh();
      }
      break;

    case WM_DWMCOLORIZATIONCOLORCHANGED:
      applyTheme();
      refresh();
      break;

    case WM_CLOSE:
      DestroyWindow(hwnd_);
      return 0;

    case WM_DESTROY:
      KillTimer(hwnd_, kAnimTimer);
      KillTimer(hwnd_, kTryTimer);
      tryStep_ = -1;
      state_.hasLive = false;
      if (focus_) focus_->onFocus(false);
      if (hooks_.openChanged) hooks_.openChanged(false);
      return 0;

    case WM_NCDESTROY: {
      HWND hwnd = hwnd_;
      hwnd_ = nullptr;
      target_.reset();
      hover_ = pressed_ = focus_ = nullptr;
      confirmingReset_ = false;
      for (HICON* icon : {&bigIcon_, &smallIcon_}) {
        if (*icon) DestroyIcon(*icon);
        *icon = nullptr;
      }
      return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
  }
  return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

}  // namespace touchi
