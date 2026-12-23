#include "win/popup_render.hpp"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>

#include "win/theme.hpp"

namespace touchi {
namespace {

using ui::Align;
using ui::Color;
using ui::Rect;
using ui::textStyle;

struct Ink {
  Color background, border, text, text2, track, accent;
};

Ink inkFor(const PopupLook& look) {
  Ink ink;
  const float bg = 0.98f * look.opacity;
  if (look.dark) {
    ink.background = Color::rgb(0x2C2C2C, bg);
    ink.border = Color{1, 1, 1, 0.09f};
    ink.text = Color{1, 1, 1, 1};
    ink.text2 = Color{1, 1, 1, 0.72f};
    ink.track = Color{1, 1, 1, 0.3f};
  } else {
    ink.background = Color::rgb(0xF9F9F9, bg);
    ink.border = Color{0, 0, 0, 0.1f};
    ink.text = Color::rgb(0x1A1A1A);
    ink.text2 = Color{0, 0, 0, 0.6f};
    ink.track = Color{0, 0, 0, 0.22f};
  }
  ink.accent = look.accent;
  return ink;
}

const wchar_t* stepLabel(Action a) {
  switch (a) {
    case Action::Seek: return L"Seek";
    case Action::Tracks: return L"Track";
    case Action::Zoom: return L"Zoom";
    case Action::Tabs: return L"Tab";
    case Action::Keys: return L"Keys";
    default: return L"";
  }
}

std::wstring countText(int steps) {
  wchar_t buf[16];
  if (steps > 0) std::swprintf(buf, 16, L"+%d", steps);
  else if (steps < 0) std::swprintf(buf, 16, L"\u2212%d", -steps);
  else std::swprintf(buf, 16, L"0");
  return buf;
}

std::wstring levelText(double level) {
  return std::to_wstring(static_cast<int>(std::lround(std::clamp(level, 0.0, 1.0) * 100)));
}

const wchar_t* unavailableText(Action a) {
  if (a == Action::Volume) return L"No audio output found";
  if (a == Action::AppVolume) return L"This app isn't playing sound";
  return L"Can't change this display";
}

float radiusFor(PopupStyle style, float w, float h) {
  switch (style) {
    case PopupStyle::Bar: return h / 2;
    case PopupStyle::Vertical: return w / 2;
    case PopupStyle::Tile: return 18;
    case PopupStyle::Minimal: return h / 2;
  }
  return 8;
}

bool showsLevel(const OsdInfo& info) { return isContinuous(info.action) && info.available; }

// A horizontal or vertical bar: rounded track with the level filled in.
void levelBar(ui::Canvas& c, float x0, float y0, float x1, float y1, float thickness, double level,
              const Ink& ink) {
  level = std::clamp(level, 0.0, 1.0);
  c.line(x0, y0, x1, y1, ink.track, thickness);
  if (level <= 0) return;
  const float fx = x0 + static_cast<float>((x1 - x0) * level);
  const float fy = y0 + static_cast<float>((y1 - y0) * level);
  c.line(x0, y0, fx, fy, ink.accent, thickness);
}

void drawBar(ui::Canvas& c, const Rect& r, float s, const PopupLook& look, const OsdInfo& info,
             const Ink& ink) {
  c.glyph(popupGlyph(info), {r.x + 12 * s, r.y, 34 * s, r.h}, 16 * s, ink.text);
  const float left = r.x + 54 * s;
  const auto body = textStyle(14 * s);
  if (showsLevel(info)) {
    const float right = look.showValue ? r.right() - 56 * s : r.right() - 22 * s;
    levelBar(c, left, r.cy(), right, r.cy(), 4 * s, info.level, ink);
    if (look.showValue)
      c.text(levelText(info.level), {r.right() - 50 * s, r.y, 34 * s, r.h},
             textStyle(14 * s, DWRITE_FONT_WEIGHT_REGULAR, Align::Center), ink.text);
  } else if (isContinuous(info.action)) {
    c.text(unavailableText(info.action), {left, r.y, r.right() - left - 18 * s, r.h}, body, ink.text);
  } else {
    c.text(stepLabel(info.action), {left, r.y, r.w - 140 * s, r.h}, body, ink.text);
    if (look.showValue)
      c.text(countText(info.steps), {r.right() - 90 * s, r.y, 70 * s, r.h},
             textStyle(14 * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::End), ink.text);
  }
}

void drawVertical(ui::Canvas& c, const Rect& r, float s, const PopupLook& look,
                  const OsdInfo& info, const Ink& ink) {
  const auto center = [&](float size, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_REGULAR) {
    return textStyle(size * s, w, Align::Center);
  };
  if (showsLevel(info)) {
    float top = r.y + 26 * s;
    if (look.showValue) {
      c.text(levelText(info.level), {r.x, r.y + 12 * s, r.w, 22 * s},
             center(13, DWRITE_FONT_WEIGHT_SEMI_BOLD), ink.text);
      top = r.y + 46 * s;
    }
    const float bottom = r.bottom() - 52 * s;
    levelBar(c, r.cx(), bottom, r.cx(), top, 6 * s, info.level, ink);
    c.glyph(popupGlyph(info), {r.x, r.bottom() - 44 * s, r.w, 30 * s}, 17 * s, ink.text);
    return;
  }
  c.glyph(popupGlyph(info), {r.x, r.y + 14 * s, r.w, 32 * s}, 18 * s, ink.text);
  // Text runs up the bar, read with the head tilted left.
  const std::wstring text = isContinuous(info.action) ? unavailableText(info.action)
                            : look.showValue
                                ? std::wstring(stepLabel(info.action)) + L"  " + countText(info.steps)
                                : std::wstring(stepLabel(info.action));
  const D2D1_MATRIX_3X2_F saved = c.transform();
  const float cy = r.y + (54 * s + r.h) / 2;
  c.setTransform(D2D1::Matrix3x2F::Rotation(-90, D2D1::Point2F(r.cx(), cy)) * saved);
  const float len = r.h - 70 * s;
  c.text(text, {r.cx() - len / 2, cy - r.w / 2, len, r.w}, center(13), ink.text);
  c.setTransform(saved);
}

void drawTile(ui::Canvas& c, const Rect& r, float s, const PopupLook& look, const OsdInfo& info,
              const Ink& ink) {
  const auto center = [&](float size, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_REGULAR) {
    return textStyle(size * s, w, Align::Center);
  };
  c.glyph(popupGlyph(info), {r.x, r.y + 22 * s, r.w, 72 * s}, 44 * s, ink.text);
  if (showsLevel(info)) {
    float barY = r.y + 130 * s;
    if (look.showValue) {
      c.text(levelText(info.level), {r.x, r.y + 100 * s, r.w, 24 * s},
             center(16, DWRITE_FONT_WEIGHT_SEMI_BOLD), ink.text);
      barY = r.y + 140 * s;
    }
    levelBar(c, r.x + 30 * s, barY, r.right() - 30 * s, barY, 4 * s, info.level, ink);
  } else if (isContinuous(info.action)) {
    ui::TextStyle wrapped = center(13);
    wrapped.wrap = true;
    c.text(unavailableText(info.action), {r.x + 14 * s, r.y + 100 * s, r.w - 28 * s, 50 * s},
           wrapped, ink.text);
  } else if (look.showValue) {
    c.text(stepLabel(info.action), {r.x, r.y + 100 * s, r.w, 20 * s}, center(13), ink.text2);
    c.text(countText(info.steps), {r.x, r.y + 120 * s, r.w, 32 * s},
           center(22, DWRITE_FONT_WEIGHT_SEMI_BOLD), ink.text);
  } else {
    c.text(stepLabel(info.action), {r.x, r.y + 108 * s, r.w, 32 * s}, center(15), ink.text);
  }
}

void drawMinimal(ui::Canvas& c, const Rect& r, float s, const PopupLook& look,
                 const OsdInfo& info, const Ink& ink) {
  if (showsLevel(info)) {
    const Rect inner = r.inset(3 * s);
    c.fillRound(inner, inner.h / 2, ink.track.fade(0.6f));
    const double level = std::clamp(info.level, 0.0, 1.0);
    if (level > 0) {
      const float w = std::max(inner.h, static_cast<float>(inner.w * level));
      c.fillRound({inner.x, inner.y, w, inner.h}, inner.h / 2, ink.accent);
    }
    return;
  }
  c.glyph(popupGlyph(info), {r.x + 8 * s, r.y, 24 * s, r.h}, 13 * s, ink.text);
  const std::wstring text = isContinuous(info.action) ? unavailableText(info.action)
                            : look.showValue           ? countText(info.steps)
                                                       : std::wstring(stepLabel(info.action));
  c.text(text, {r.x + 34 * s, r.y, r.w - 46 * s, r.h},
         textStyle(13 * s, DWRITE_FONT_WEIGHT_SEMI_BOLD), ink.text);
}

}  // namespace

wchar_t actionGlyph(Action a) {
  switch (a) {
    case Action::None: return 0xE711;
    case Action::Volume: return 0xE767;
    case Action::Brightness: return 0xE706;
    case Action::Seek: return 0xEB9D;
    case Action::Tracks: return 0xE893;
    case Action::Zoom: return 0xE8A3;
    case Action::Tabs: return 0xE737;
    case Action::Keys: return 0xE765;
    case Action::Scroll: return 0xE8CB;
    case Action::Desktops: return 0xE7C4;
    case Action::Apps: return 0xE8AB;
    case Action::AppVolume: return 0xEC4F;
  }
  return L' ';
}

wchar_t popupGlyph(const OsdInfo& info) {
  const bool forward = info.steps >= 0;
  switch (info.action) {
    case Action::Volume:
      if (info.muted || info.level <= 0.001) return 0xE74F;
      return info.level < 0.34 ? 0xE993 : info.level < 0.67 ? 0xE994 : 0xE995;
    case Action::AppVolume:
      return info.muted || info.level <= 0.001 ? 0xE74F : 0xEC4F;
    case Action::Seek: return forward ? 0xEB9D : 0xEB9E;
    case Action::Tracks: return forward ? 0xE893 : 0xE892;
    case Action::Zoom: return forward ? 0xE8A3 : 0xE71F;
    case Action::Tabs: return forward ? 0xE72A : 0xE72B;
    default: return actionGlyph(info.action);
  }
}

PopupLook popupLook(const PopupSettings& settings, bool appDark) {
  PopupLook look;
  look.style = settings.style;
  look.dark = settings.theme == Appearance::Auto ? appDark : settings.theme == Appearance::Dark;
  look.accent = settings.systemAccent ? Color::ref(accentColor(look.dark))
                                      : Color::rgb(settings.accent);
  look.opacity = static_cast<float>(settings.opacityPercent / 100.0);
  look.showValue = settings.showValue;
  return look;
}

D2D1_SIZE_F popupSize(const PopupLook& look, const OsdInfo& info) {
  switch (look.style) {
    case PopupStyle::Bar: return {272, 48};
    case PopupStyle::Vertical: return {56, 220};
    case PopupStyle::Tile: return {168, 168};
    case PopupStyle::Minimal:
      if (showsLevel(info)) return {240, 14};
      if (isContinuous(info.action)) return {206, 34};
      return {look.showValue ? 92.0f : 104.0f, 34};
  }
  return {272, 48};
}

void drawPopupFrame(ui::Canvas& c, const Rect& r, const PopupLook& look, const OsdInfo& info,
                    bool shadow) {
  const D2D1_SIZE_F base = popupSize(look, info);
  const float s = r.w / base.width;
  const float radius = radiusFor(look.style, r.w, r.h);
  const Ink ink = inkFor(look);
  if (shadow) c.shadow(r, radius, kPopupShadow * s * 0.75f, 0.32f * (0.4f + 0.6f * look.opacity));
  c.fillRound(r, radius, ink.background);
  c.strokeRound(r, radius, ink.border, std::max(1.0f, s));
}

void drawPopup(ui::Canvas& c, const Rect& r, const PopupLook& look, const OsdInfo& info,
               bool shadow) {
  drawPopupFrame(c, r, look, info, shadow);
  drawPopupContent(c, r, look, info);
}

void drawPopupContent(ui::Canvas& c, const Rect& r, const PopupLook& look, const OsdInfo& info) {
  const D2D1_SIZE_F base = popupSize(look, info);
  const float s = r.w / base.width;
  const Ink ink = inkFor(look);
  switch (look.style) {
    case PopupStyle::Bar: drawBar(c, r, s, look, info, ink); break;
    case PopupStyle::Vertical: drawVertical(c, r, s, look, info, ink); break;
    case PopupStyle::Tile: drawTile(c, r, s, look, info, ink); break;
    case PopupStyle::Minimal: drawMinimal(c, r, s, look, info, ink); break;
  }
}

}  // namespace touchi
