#include "win/ui/widgets.hpp"

#include <algorithm>
#include <cmath>

#include "win/theme.hpp"

namespace touchi::ui {
namespace {

constexpr float kControlRadius = 4;
constexpr float kCardRadius = 8;
constexpr float kTileRadius = 6;
constexpr ULONGLONG kToggleMs = 160;

constexpr wchar_t kGlyphAdd = 0xE710;

Color white(float a) { return {1, 1, 1, a}; }
Color black(float a) { return {0, 0, 0, a}; }

float easeOut(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

bool held(int vk) { return GetKeyState(vk) < 0; }

std::wstring modifiersText() {
  std::wstring s;
  if (held(VK_CONTROL)) s += L"Ctrl+";
  if (held(VK_SHIFT)) s += L"Shift+";
  if (held(VK_MENU)) s += L"Alt+";
  if (held(VK_LWIN) || held(VK_RWIN)) s += L"Win+";
  return s;
}

}  // namespace

Palette makePalette(bool dark) {
  Palette p;
  p.dark = dark;
  const Color accent = Color::ref(accentColor(dark));
  if (dark) {
    p.window = Color::rgb(0x202020);
    p.text = white(1);
    p.text2 = white(0.786f);
    p.text3 = white(0.544f);
    p.textDisabled = white(0.363f);
    p.accent = accent;
    p.accentHover = accent.fade(0.9f);
    p.accentPressed = accent.fade(0.8f);
    p.accentDisabled = white(0.158f);
    p.onAccent = black(1);
    p.card = white(0.0512f);
    p.cardHover = white(0.0837f);
    p.cardStroke = black(0.1f);
    p.control = white(0.0605f);
    p.controlHover = white(0.0837f);
    p.controlPressed = white(0.0326f);
    p.controlStroke = white(0.0698f);
    p.controlStrokeBottom = white(0.093f);
    p.subtleHover = white(0.0605f);
    p.subtlePressed = white(0.0419f);
    p.divider = white(0.0837f);
    p.strongStroke = white(0.544f);
    p.thumb = Color::rgb(0x454545);
    p.thumbStroke = white(0.093f);
    p.focus = white(1);
    p.danger = Color::rgb(0xFF99A4);
  } else {
    p.window = Color::rgb(0xF3F3F3);
    p.text = black(0.894f);
    p.text2 = black(0.62f);
    p.text3 = black(0.446f);
    p.textDisabled = black(0.361f);
    p.accent = accent;
    p.accentHover = accent.fade(0.9f);
    p.accentPressed = accent.fade(0.8f);
    p.accentDisabled = black(0.217f);
    p.onAccent = white(1);
    p.card = white(0.7f);
    p.cardHover = Color::rgb(0xF9F9F9, 0.5f);
    p.cardStroke = black(0.0578f);
    p.control = white(0.7f);
    p.controlHover = Color::rgb(0xF9F9F9, 0.5f);
    p.controlPressed = Color::rgb(0xF9F9F9, 0.3f);
    p.controlStroke = black(0.0578f);
    p.controlStrokeBottom = black(0.1622f);
    p.subtleHover = black(0.0373f);
    p.subtlePressed = black(0.0241f);
    p.divider = black(0.0803f);
    p.strongStroke = black(0.446f);
    p.thumb = white(1);
    p.thumbStroke = black(0.0578f);
    p.focus = black(0.894f);
    p.danger = Color::rgb(0xC42B1C);
  }
  return p;
}

void Widget::focusRing(Canvas& c, const PaintState& s, const Rect& r, float radius) {
  if (s.focused) c.strokeRound(r.inset(-3), radius + 3, s.p.focus, 2);
}

// ------------------------------------------------------------------ Label

void Label::paint(Canvas& c, const PaintState& s) {
  Color color = s.p.text;
  switch (tone) {
    case Tone::Primary: color = s.p.text; break;
    case Tone::Secondary: color = s.p.text2; break;
    case Tone::Tertiary: color = s.p.text3; break;
    case Tone::Accent: color = s.p.accent; break;
    case Tone::Danger: color = s.p.danger; break;
  }
  if (!enabled) color = s.p.textDisabled;
  c.text(text, rect, style, color);
}

// ------------------------------------------------------------------ Card

void Card::paint(Canvas& c, const PaintState& s) {
  c.fillRound(rect, kCardRadius, s.p.card);
  c.strokeRound(rect, kCardRadius, s.p.cardStroke);
  if (title.empty()) return;

  float x = rect.x + 18;
  if (glyph) {
    const Rect at = alignTop ? Rect{rect.x + 16, rect.y + 14, 24, 24} : Rect{rect.x + 16, rect.y, 24, rect.h};
    c.glyph(glyph, at, 18, enabled ? s.p.text : s.p.textDisabled);
    x = rect.x + 58;
  }
  if (alignTop) {
    c.text(title, {x, rect.y + 16, rect.right() - x - 18, 20}, textStyle(14), enabled ? s.p.text : s.p.textDisabled);
    return;
  }
  const float right = textRight > 0 ? textRight : rect.right() - 18;
  const Rect text{x, rect.y, std::max(0.0f, right - x), rect.h};
  const Color titleColor = enabled ? s.p.text : s.p.textDisabled;
  if (description.empty()) {
    c.text(title, text, textStyle(14), titleColor);
    return;
  }
  TextStyle descStyle = textStyle(12);
  descStyle.wrap = true;
  descStyle.valign = Align::Start;
  const float descHeight = c.measure(description, descStyle, text.w).height;
  const float total = 20 + descHeight;
  const float top = rect.cy() - total / 2;
  c.text(title, {text.x, top, text.w, 20}, textStyle(14), titleColor);
  c.text(description, {text.x, top + 20, text.w, descHeight + 2}, descStyle,
         enabled ? s.p.text2 : s.p.textDisabled);
}

// ------------------------------------------------------------------ NavItem

void NavItem::paint(Canvas& c, const PaintState& s) {
  Color fill{0, 0, 0, 0};
  if (s.pressed) fill = s.p.subtlePressed;
  else if (selected || s.hovered) fill = s.p.subtleHover;
  c.fillRound(rect, kControlRadius, fill);
  c.glyph(glyph, {rect.x + 12, rect.y, 24, rect.h}, 16, s.p.text);
  c.text(text, {rect.x + 48, rect.y, rect.w - 56, rect.h}, textStyle(14), s.p.text);
  focusRing(c, s, rect, kControlRadius);
}

void NavItem::onRelease(float, float, bool inside) {
  if (inside && onClick) onClick();
}

bool NavItem::onKey(UINT vk) {
  if (vk != VK_SPACE && vk != VK_RETURN) return false;
  if (onClick) onClick();
  return true;
}

// ------------------------------------------------------------------ Button

float Button::preferredWidth(Canvas& c) const {
  float textWidth = c.measure(text, textStyle(14)).width;
  if (maxTextWidth > 0) textWidth = std::min(textWidth, maxTextWidth);
  float w = textWidth + 32;
  if (glyph) w += 24;
  if (dropdown) w += 24;
  return std::ceil(w);
}

void Button::paint(Canvas& c, const PaintState& s) {
  Color fill, textColor;
  if (accent) {
    fill = !enabled ? s.p.accentDisabled
           : s.pressed ? s.p.accentPressed
           : s.hovered ? s.p.accentHover
                       : s.p.accent;
    textColor = enabled ? s.p.onAccent : (s.p.dark ? white(0.53f) : white(1));
  } else {
    fill = s.pressed ? s.p.controlPressed : s.hovered && enabled ? s.p.controlHover : s.p.control;
    textColor = !enabled ? s.p.textDisabled : s.pressed ? s.p.text2 : s.p.text;
  }
  c.fillRound(rect, kControlRadius, fill);
  if (!accent) {
    c.strokeRound(rect, kControlRadius, s.p.controlStroke);
    if (!s.pressed) {
      c.pushRoundClip(rect, kControlRadius);
      c.fillRect({rect.x, rect.bottom() - 1, rect.w, 1}, s.p.controlStrokeBottom);
      c.popLayer();
    }
  }
  const TextStyle style = textStyle(14, DWRITE_FONT_WEIGHT_REGULAR, Align::Center);
  if (dropdown) {
    float x = rect.x + 12;
    if (glyph) {
      c.glyph(glyph, {x, rect.y, 16, rect.h}, 14, textColor);
      x += 24;
    }
    const TextStyle left = textStyle(14);
    c.text(text, {x, rect.y, rect.right() - 32 - x, rect.h}, left, textColor);
    c.glyph(0xE70D, {rect.right() - 28, rect.y, 16, rect.h}, 10, s.p.text2);
  } else if (glyph) {
    const float textWidth = c.measure(text, style).width;
    const float total = 16 + 8 + textWidth;
    const float x = rect.cx() - total / 2;
    c.glyph(glyph, {x, rect.y, 16, rect.h}, 14, textColor);
    c.text(text, {x + 24, rect.y, textWidth + 4, rect.h}, textStyle(14), textColor);
  } else {
    c.text(text, rect, style, textColor);
  }
  focusRing(c, s, rect, kControlRadius);
}

void Button::onRelease(float, float, bool inside) {
  if (inside && enabled && onClick) onClick();
}

bool Button::onKey(UINT vk) {
  if (vk != VK_SPACE && vk != VK_RETURN) return false;
  if (onClick) onClick();
  return true;
}

// ------------------------------------------------------------------ Toggle

float Toggle::knob(ULONGLONG now) const {
  if (changedAt_ == 0) return on_ ? 1.0f : 0.0f;
  const float t = std::clamp(static_cast<float>(now - changedAt_) / kToggleMs, 0.0f, 1.0f);
  return on_ ? easeOut(t) : 1 - easeOut(t);
}

bool Toggle::animating(ULONGLONG now) const {
  return changedAt_ != 0 && now - changedAt_ < kToggleMs;
}

void Toggle::set(bool on, bool animate) {
  if (on == on_ && !animate) {
    changedAt_ = 0;
    return;
  }
  on_ = on;
  changedAt_ = animate ? GetTickCount64() : 0;
  if (animate && host) host->animate();
  invalidate();
}

void Toggle::paint(Canvas& c, const PaintState& s) {
  const Rect track{switchFirst ? rect.x : rect.right() - 40, rect.cy() - 10, 40, 20};
  const float t = knob(s.now);
  const Palette& p = s.p;

  if (showState) {
    const Rect label = switchFirst ? Rect{track.right() + 12, rect.y, rect.right() - track.right() - 12, rect.h}
                                   : Rect{rect.x, rect.y, track.x - 12 - rect.x, rect.h};
    c.text(on_ ? L"On" : L"Off", label,
           textStyle(14, DWRITE_FONT_WEIGHT_REGULAR, switchFirst ? Align::Start : Align::End),
           enabled ? p.text : p.textDisabled);
  }

  // The track crossfades between the outlined "off" look and the filled "on" look.
  const Color offFill = p.dark ? black(0.1f) : black(0.024f);
  const Color offStroke = enabled ? p.strongStroke : p.textDisabled;
  const Color onFill = !enabled ? p.accentDisabled : s.hovered ? p.accentHover : p.accent;
  c.fillRound(track, 10, offFill.mix(onFill, t));
  c.strokeRound(track, 10, offStroke.fade(1 - t));

  const Color offKnob = enabled ? p.text2 : p.textDisabled;
  const Color onKnob = enabled ? p.onAccent : (p.dark ? white(0.53f) : white(1));
  float kw = 12, kh = 12;
  if (enabled && s.pressed) kw = 17, kh = 14;
  else if (enabled && s.hovered) kw = kh = 14;
  const float left = track.x + 10, right = track.right() - 10;
  float cx = left + (right - left) * t;
  cx = std::clamp(cx, track.x + 3 + kw / 2, track.right() - 3 - kw / 2);
  c.fillRound({cx - kw / 2, track.cy() - kh / 2, kw, kh}, kh / 2, offKnob.mix(onKnob, t));
  focusRing(c, s, track, 10);
}

void Toggle::onRelease(float, float, bool inside) {
  if (!inside || !enabled) return;
  set(!on_, true);
  if (onChange) onChange(on_);
}

bool Toggle::onKey(UINT vk) {
  if (vk != VK_SPACE && vk != VK_RETURN) return false;
  set(!on_, true);
  if (onChange) onChange(on_);
  return true;
}

// ------------------------------------------------------------------ Slider

Rect Slider::track() const { return {rect.x + 10, rect.y + 34, rect.w - 20, 4}; }

bool Slider::hit(float x, float y) const {
  return x >= rect.x && x < rect.right() && y >= rect.y + 22 && y < rect.bottom();
}

void Slider::paint(Canvas& c, const PaintState& s) {
  const Palette& p = s.p;
  c.text(title, {rect.x, rect.y, rect.w - 90, 20}, textStyle(14), enabled ? p.text : p.textDisabled);
  if (format) {
    c.text(format(value), {rect.right() - 120, rect.y, 120, 20},
           textStyle(14, DWRITE_FONT_WEIGHT_REGULAR, Align::End), enabled ? p.text2 : p.textDisabled);
  }
  const Rect t = track();
  const float f = max > min ? static_cast<float>((value - min) / (max - min)) : 0;
  const float x = t.x + t.w * std::clamp(f, 0.0f, 1.0f);
  const Color fill = enabled ? p.accent : p.accentDisabled;
  c.fillRound(t, 2, enabled ? p.strongStroke : p.textDisabled);
  c.fillRound({t.x, t.y, x - t.x, t.h}, 2, fill);
  c.fillCircle(x, t.cy(), 10, p.thumb);
  c.strokeCircle(x, t.cy(), 9.5f, p.thumbStroke);
  const float inner = !enabled ? 6 : (s.pressed || dragging_) ? 5 : s.hovered ? 7 : 6;
  c.fillCircle(x, t.cy(), inner, fill);
  if (s.focused) c.strokeRound({rect.x - 2, t.cy() - 14, rect.w + 4, 28}, 6, p.focus, 2);
}

void Slider::moveTo(double v) {
  if (step > 0) v = min + std::round((v - min) / step) * step;
  v = std::clamp(v, min, max);
  if (std::abs(v - value) < 1e-9) return;
  value = v;
  if (onChange) onChange(value);
  invalidate();
}

void Slider::onPress(float x, float) {
  if (!enabled) return;
  dragging_ = true;
  onDrag(x, 0);
}

void Slider::onDrag(float x, float) {
  if (!dragging_) return;
  const Rect t = track();
  const double f = std::clamp((x - t.x) / t.w, 0.0f, 1.0f);
  moveTo(min + f * (max - min));
}

void Slider::onRelease(float, float, bool) {
  dragging_ = false;
  invalidate();
}

bool Slider::onKey(UINT vk) {
  const double page = std::max(step, std::round((max - min) / 10 / step) * step);
  switch (vk) {
    case VK_LEFT:
    case VK_DOWN: moveTo(value - step); return true;
    case VK_RIGHT:
    case VK_UP: moveTo(value + step); return true;
    case VK_PRIOR: moveTo(value + page); return true;
    case VK_NEXT: moveTo(value - page); return true;
    case VK_HOME: moveTo(min); return true;
    case VK_END: moveTo(max); return true;
  }
  return false;
}

// ------------------------------------------------------------------ Segmented

Rect Segmented::segment(int i) const {
  const float w = rect.w / static_cast<float>(options.size());
  return {rect.x + w * i, rect.y, w, rect.h};
}

int Segmented::indexAt(float x) const {
  if (options.empty()) return -1;
  const int i = static_cast<int>((x - rect.x) / (rect.w / options.size()));
  return std::clamp(i, 0, static_cast<int>(options.size()) - 1);
}

void Segmented::paint(Canvas& c, const PaintState& s) {
  const Palette& p = s.p;
  c.fillRound(rect, 6, p.dark ? black(0.1f) : black(0.03f));
  c.strokeRound(rect, 6, p.controlStroke);
  for (int i = 0; i < static_cast<int>(options.size()); ++i) {
    const Rect seg = segment(i).inset(3);
    const bool sel = i == selected;
    if (sel) {
      c.fillRound(seg, 4, p.dark ? white(0.0837f) : white(1));
      c.strokeRound(seg, 4, p.controlStroke);
      c.fillRound({seg.cx() - 8, seg.bottom() - 4, 16, 3}, 1.5f, enabled ? p.accent : p.accentDisabled);
    } else if (enabled && i == pressed_) {
      c.fillRound(seg, 4, p.subtlePressed);
    } else if (enabled && i == hover_) {
      c.fillRound(seg, 4, p.subtleHover);
    }
    c.text(options[i], seg.offset(0, -1),
           textStyle(13, sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_REGULAR, Align::Center),
           !enabled ? p.textDisabled : sel ? p.text : p.text2);
  }
  focusRing(c, s, rect, 6);
}

void Segmented::onHover(float x, float) {
  const int i = indexAt(x);
  if (i != hover_) {
    hover_ = i;
    invalidate();
  }
}

void Segmented::onLeave() {
  hover_ = -1;
  invalidate();
}

void Segmented::onPress(float x, float) {
  pressed_ = indexAt(x);
  invalidate();
}

void Segmented::onRelease(float x, float, bool inside) {
  const int i = indexAt(x);
  if (inside && i == pressed_) choose(i);
  pressed_ = -1;
  invalidate();
}

void Segmented::choose(int i) {
  if (!enabled || i < 0 || i >= static_cast<int>(options.size()) || i == selected) return;
  selected = i;
  invalidate();
  if (onChange) onChange(i);
}

bool Segmented::onKey(UINT vk) {
  switch (vk) {
    case VK_LEFT: choose(selected - 1); return true;
    case VK_RIGHT: choose(selected + 1); return true;
    case VK_HOME: choose(0); return true;
    case VK_END: choose(static_cast<int>(options.size()) - 1); return true;
  }
  return false;
}

// ------------------------------------------------------------------ TileGrid

float TileGrid::heightFor(float) const {
  const int rows = (static_cast<int>(items.size()) + columns - 1) / columns;
  return rows * tileHeight + std::max(0, rows - 1) * gap;
}

Rect TileGrid::tile(int i) const {
  const float w = (rect.w - gap * (columns - 1)) / columns;
  const int col = i % columns, row = i / columns;
  return {rect.x + col * (w + gap), rect.y + row * (tileHeight + gap), w, tileHeight};
}

int TileGrid::indexAt(float x, float y) const {
  for (int i = 0; i < static_cast<int>(items.size()); ++i)
    if (tile(i).contains(x, y)) return i;
  return -1;
}

void TileGrid::paint(Canvas& c, const PaintState& s) {
  const Palette& p = s.p;
  for (int i = 0; i < static_cast<int>(items.size()); ++i) {
    const Rect r = tile(i);
    const bool sel = i == selected;
    Color fill = p.control;
    if (sel) fill = p.accent.alpha(p.dark ? 0.16f : 0.1f);
    else if (enabled && i == pressed_) fill = p.controlPressed;
    else if (enabled && i == hover_) fill = p.controlHover;
    c.fillRound(r, kTileRadius, fill);
    if (sel) {
      c.strokeRound(r, kTileRadius, enabled ? p.accent : p.accentDisabled, 1.5f);
    } else {
      c.strokeRound(r, kTileRadius, p.controlStroke);
    }
    const Color ink = !enabled ? p.textDisabled : sel ? p.accent : p.text;
    c.glyph(items[i].glyph, {r.x + 10, r.y, 24, r.h}, 16, ink);
    c.text(items[i].text, {r.x + 42, r.y, r.w - 48, r.h},
           textStyle(14, sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_REGULAR),
           enabled ? p.text : p.textDisabled);
    if (sel) focusRing(c, s, r, kTileRadius);
  }
}

void TileGrid::onHover(float x, float y) {
  const int i = indexAt(x, y);
  if (i != hover_) {
    hover_ = i;
    invalidate();
  }
}

void TileGrid::onLeave() {
  hover_ = -1;
  invalidate();
}

void TileGrid::onPress(float x, float y) {
  pressed_ = indexAt(x, y);
  invalidate();
}

void TileGrid::onRelease(float x, float y, bool inside) {
  const int i = indexAt(x, y);
  if (inside && i == pressed_) choose(i);
  pressed_ = -1;
  invalidate();
}

void TileGrid::choose(int i) {
  if (!enabled || i < 0 || i >= static_cast<int>(items.size()) || i == selected) return;
  selected = i;
  invalidate();
  if (onChange) onChange(i);
}

bool TileGrid::onKey(UINT vk) {
  const int n = static_cast<int>(items.size());
  switch (vk) {
    case VK_LEFT: choose(selected - 1); return true;
    case VK_RIGHT: choose(selected + 1); return true;
    case VK_UP:
      if (selected - columns >= 0) choose(selected - columns);
      return true;
    case VK_DOWN:
      if (selected + columns < n) choose(selected + columns);
      return true;
    case VK_HOME: choose(0); return true;
    case VK_END: choose(n - 1); return true;
  }
  return false;
}

// ------------------------------------------------------------------ KeyField

void KeyField::paint(Canvas& c, const PaintState& s) {
  const Palette& p = s.p;
  const Color fill = focused_ ? (p.dark ? Color::rgb(0x1E1E1E, 0.7f) : white(1))
                     : s.hovered && enabled ? p.controlHover
                                            : p.control;
  c.fillRound(rect, kControlRadius, fill);
  c.strokeRound(rect, kControlRadius, p.controlStroke);
  c.pushRoundClip(rect, kControlRadius);
  if (focused_) c.fillRect({rect.x, rect.bottom() - 2, rect.w, 2}, p.accent);
  else c.fillRect({rect.x, rect.bottom() - 1, rect.w, 1}, p.strongStroke);
  c.popLayer();

  const Rect text = rect.inset(12, 0);
  const TextStyle style = textStyle(14);
  if (focused_ && !held_.empty()) {
    c.text(held_ + L"\u2026", text, style, p.text);
  } else if (!value.empty()) {
    c.text(widen(value), text, style, enabled ? p.text : p.textDisabled);
  } else if (focused_) {
    c.text(L"Press keys", text, style, p.accent);
  } else {
    c.text(L"Click to set", text, style, p.text3);
  }
}

bool KeyField::onKey(UINT vk) {
  const bool ctrl = held(VK_CONTROL), alt = held(VK_MENU), shift = held(VK_SHIFT);
  const bool win = held(VK_LWIN) || held(VK_RWIN);
  // Plain Tab and Escape keep their usual jobs, so the field can be left without a mouse.
  if ((vk == VK_TAB || vk == VK_ESCAPE) && !ctrl && !alt && !win) return false;
  if (vk == VK_PROCESSKEY || vk == VK_PACKET) return true;
  if (isModifierKey(vk)) {
    held_ = modifiersText();
    invalidate();
    return true;
  }
  KeyCombo combo;
  combo.vk = vk;
  combo.ctrl = ctrl;
  combo.shift = shift;
  combo.alt = alt;
  combo.win = win;
  const bool plain = !ctrl && !shift && !alt && !win;
  value = (plain && vk == VK_BACK) ? std::string() : formatKeyCombo(combo);  // Backspace clears
  held_.clear();
  invalidate();
  if (onChange) onChange(value);
  return true;
}

void KeyField::onKeyUp(UINT vk) {
  if (!isModifierKey(vk)) return;
  held_ = modifiersText();
  invalidate();
}

void KeyField::onFocus(bool gained) {
  focused_ = gained;
  held_.clear();
  invalidate();
}

// ------------------------------------------------------------------ Swatches

Rect Swatches::item(int i) const {
  if (i == 0) return {rect.x, rect.cy() - 14, 92, 28};
  return {rect.x + 100 + (i - 1) * 30.0f, rect.cy() - 12, 24, 24};
}

int Swatches::indexAt(float x, float y) const {
  for (int i = 0; i < count(); ++i)
    if (item(i).inset(-2).contains(x, y)) return i;
  return -1;
}

int Swatches::current() const {
  if (system) return 0;
  for (size_t i = 0; i < presets.size(); ++i)
    if (presets[i] == rgb) return static_cast<int>(i) + 1;
  return count() - 1;
}

void Swatches::paint(Canvas& c, const PaintState& s) {
  const Palette& p = s.p;
  const int sel = current();
  const int focusIndex = focusIndex_ >= 0 ? focusIndex_ : sel;
  for (int i = 0; i < count(); ++i) {
    const Rect r = item(i);
    const bool custom = i == count() - 1;
    if (i == 0) {
      c.fillRound(r, 14, i == hover_ ? p.controlHover : p.control);
      c.strokeRound(r, 14, p.controlStroke);
      c.fillCircle(r.x + 15, r.cy(), 7, systemAccent);
      c.text(L"Windows", {r.x + 28, r.y, r.w - 32, r.h}, textStyle(13), enabled ? p.text : p.textDisabled);
    } else if (custom) {
      if (sel == i) {
        c.fillCircle(r.cx(), r.cy(), 10, Color::rgb(rgb));
        c.strokeCircle(r.cx(), r.cy(), 10, p.controlStroke);
      } else {
        c.fillCircle(r.cx(), r.cy(), 10, i == hover_ ? p.controlHover : p.control);
        c.strokeCircle(r.cx(), r.cy(), 9.5f, p.strongStroke.fade(0.6f));
        c.glyph(kGlyphAdd, r, 10, p.text2);
      }
    } else {
      c.fillCircle(r.cx(), r.cy(), 10, Color::rgb(presets[i - 1]));
      c.strokeCircle(r.cx(), r.cy(), 9.5f, black(0.12f));
    }
    if (i == sel) {
      if (i == 0) c.strokeRound(r.inset(-3), 17, p.text, 2);
      else c.strokeCircle(r.cx(), r.cy(), 13, p.text, 2);
    } else if (i == hover_ && i != 0 && !custom) {
      c.strokeCircle(r.cx(), r.cy(), 13, p.text3, 1.5f);
    }
    if (s.focused && i == focusIndex) {
      if (i == 0) c.strokeRound(r.inset(-6), 20, p.focus, 1.5f);
      else c.strokeCircle(r.cx(), r.cy(), 15.5f, p.focus, 1.5f);
    }
  }
}

void Swatches::onHover(float x, float y) {
  const int i = indexAt(x, y);
  if (i != hover_) {
    hover_ = i;
    invalidate();
  }
}

void Swatches::onLeave() {
  hover_ = -1;
  invalidate();
}

void Swatches::onRelease(float x, float y, bool inside) {
  const int i = indexAt(x, y);
  if (inside && i >= 0) {
    focusIndex_ = -1;
    choose(i);
  }
}

void Swatches::choose(int i) {
  if (!enabled) return;
  if (i == 0) {
    system = true;
  } else if (i == count() - 1) {
    uint32_t picked = system ? 0x0078D4 : rgb;
    if (!pickCustom || !pickCustom(picked)) return;
    system = false;
    rgb = picked;
  } else {
    system = false;
    rgb = presets[i - 1];
  }
  invalidate();
  if (onChange) onChange(system, rgb);
}

bool Swatches::onKey(UINT vk) {
  int f = focusIndex_ >= 0 ? focusIndex_ : current();
  switch (vk) {
    case VK_LEFT: f = std::max(0, f - 1); break;
    case VK_RIGHT: f = std::min(count() - 1, f + 1); break;
    case VK_SPACE:
    case VK_RETURN: choose(f); return true;
    default: return false;
  }
  focusIndex_ = f;
  if (f != count() - 1) choose(f);  // the custom colour opens a dialog: only on Enter
  invalidate();
  return true;
}

}  // namespace touchi::ui
