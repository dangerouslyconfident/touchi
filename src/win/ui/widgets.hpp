#pragma once

// A small retained-mode widget set drawn with Direct2D, styled after Windows
// 11's controls, with light and dark palettes. The window that hosts the
// widgets dispatches input and paints them (see SettingsWindow).
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "win/keys.hpp"
#include "win/ui/canvas.hpp"

namespace touchi::ui {

struct Palette {
  bool dark = false;
  Color window;  // background where there's no Mica
  Color text, text2, text3, textDisabled;
  Color accent, accentHover, accentPressed, accentDisabled, onAccent;
  Color card, cardHover, cardStroke;
  Color control, controlHover, controlPressed, controlStroke, controlStrokeBottom;
  Color subtleHover, subtlePressed;
  Color divider;
  Color strongStroke;  // toggle outlines, slider tracks
  Color thumb, thumbStroke;
  Color focus;
  Color danger;
};

Palette makePalette(bool dark);

struct PaintState {
  const Palette& p;
  bool hovered = false;
  bool pressed = false;
  bool focused = false;  // has keyboard focus and focus cues are showing
  ULONGLONG now = 0;     // milliseconds, for animations
};

class Widget;

class Host {
 public:
  virtual ~Host() = default;
  virtual void invalidate() = 0;
  virtual void animate() = 0;  // repaint every frame while any widget is animating
  virtual bool hasFocus(const Widget* w) const = 0;
  virtual void scrollIntoView(const Widget* w) = 0;
};

class Widget {
 public:
  virtual ~Widget() = default;

  Rect rect;
  bool visible = true;
  bool enabled = true;
  int page = -1;  // the settings page it belongs to; -1 = always shown
  Host* host = nullptr;

  virtual void paint(Canvas& c, const PaintState& s) = 0;
  virtual bool hit(float x, float y) const { return rect.contains(x, y); }
  virtual bool interactive() const { return focusable(); }
  virtual bool focusable() const { return false; }
  virtual bool wantsAllKeys() const { return false; }  // even Alt combos, when focused
  virtual bool animating(ULONGLONG) const { return false; }

  virtual void onPress(float, float) {}
  virtual void onDrag(float, float) {}
  virtual void onRelease(float, float, bool /*inside*/) {}
  virtual void onHover(float, float) {}
  virtual void onLeave() {}
  virtual bool onKey(UINT /*vk*/) { return false; }
  virtual void onKeyUp(UINT) {}
  virtual void onFocus(bool /*gained*/) {}

 protected:
  void invalidate() const {
    if (host) host->invalidate();
  }
  static void focusRing(Canvas& c, const PaintState& s, const Rect& r, float radius);
};

// Text that doesn't respond to input.
class Label : public Widget {
 public:
  enum class Tone { Primary, Secondary, Tertiary, Accent, Danger };
  Label(std::wstring text, TextStyle style, Tone tone = Tone::Primary)
      : text(std::move(text)), style(style), tone(tone) {}
  void paint(Canvas& c, const PaintState& s) override;

  std::wstring text;
  TextStyle style;
  Tone tone;
};

// A rounded panel. With a title it becomes a settings row: optional icon,
// title and description on the left, its control placed on the right by the layout.
class Card : public Widget {
 public:
  Card() = default;
  Card(wchar_t glyph, std::wstring title, std::wstring description)
      : glyph(glyph), title(std::move(title)), description(std::move(description)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool hit(float, float) const override { return false; }

  wchar_t glyph = 0;
  std::wstring title, description;
  float textRight = 0;    // where the text must stop, leaving room for the control
  bool alignTop = false;  // title at the top, for cards holding a block of text
};

class NavItem : public Widget {
 public:
  NavItem(wchar_t glyph, std::wstring text, std::function<void()> onClick)
      : glyph(glyph), text(std::move(text)), onClick(std::move(onClick)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return true; }
  void onRelease(float, float, bool inside) override;
  bool onKey(UINT vk) override;

  wchar_t glyph;
  std::wstring text;
  bool selected = false;
  std::function<void()> onClick;
};

class Button : public Widget {
 public:
  Button(std::wstring text, std::function<void()> onClick, bool accent = false, wchar_t glyph = 0)
      : text(std::move(text)), accent(accent), glyph(glyph), onClick(std::move(onClick)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return enabled; }
  void onRelease(float, float, bool inside) override;
  bool onKey(UINT vk) override;
  // Width that fits the text, for layouts.
  float preferredWidth(Canvas& c) const;

  std::wstring text;
  bool accent;
  wchar_t glyph;
  std::function<void()> onClick;
  bool dropdown = false;  // opens a menu: text on the left, a chevron on the right
  float maxTextWidth = 0; // longer text is cut short with an ellipsis; 0 = no limit
};

class Toggle : public Widget {
 public:
  explicit Toggle(std::function<void(bool)> onChange) : onChange(std::move(onChange)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return enabled; }
  bool animating(ULONGLONG now) const override;
  void onRelease(float, float, bool inside) override;
  bool onKey(UINT vk) override;
  void set(bool on, bool animate = false);
  bool value() const { return on_; }

  bool showState = true;     // "On" / "Off" next to the switch
  bool switchFirst = false;  // switch at the left with the text after it, else the other way
  std::function<void(bool)> onChange;

 private:
  float knob(ULONGLONG now) const;  // 0 = off, 1 = on
  bool on_ = false;
  ULONGLONG changedAt_ = 0;
};

// A title and value on one line, the slider underneath.
class Slider : public Widget {
 public:
  Slider(std::wstring title, double min, double max, double step,
         std::function<std::wstring(double)> format, std::function<void(double)> onChange)
      : title(std::move(title)), min(min), max(max), step(step), format(std::move(format)),
        onChange(std::move(onChange)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool hit(float x, float y) const override;
  bool focusable() const override { return enabled; }
  void onPress(float x, float y) override;
  void onDrag(float x, float y) override;
  void onRelease(float, float, bool) override;
  bool onKey(UINT vk) override;
  void set(double v) { value = v; }

  std::wstring title;
  double min, max, step;
  double value = 0;
  std::function<std::wstring(double)> format;
  std::function<void(double)> onChange;

 private:
  Rect track() const;
  void moveTo(double v);
  bool dragging_ = false;
};

// A row of mutually exclusive choices.
class Segmented : public Widget {
 public:
  Segmented(std::vector<std::wstring> options, std::function<void(int)> onChange)
      : options(std::move(options)), onChange(std::move(onChange)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return enabled; }
  void onHover(float x, float y) override;
  void onLeave() override;
  void onPress(float x, float y) override;
  void onRelease(float x, float y, bool inside) override;
  bool onKey(UINT vk) override;

  std::vector<std::wstring> options;
  int selected = 0;
  std::function<void(int)> onChange;

 private:
  int indexAt(float x) const;
  Rect segment(int i) const;
  void choose(int i);
  int hover_ = -1;
  int pressed_ = -1;
};

// A grid of icon + label tiles, one of which is selected.
class TileGrid : public Widget {
 public:
  struct Item {
    wchar_t glyph;
    std::wstring text;
  };
  TileGrid(std::vector<Item> items, int columns, std::function<void(int)> onChange)
      : items(std::move(items)), columns(columns), onChange(std::move(onChange)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return enabled; }
  void onHover(float x, float y) override;
  void onLeave() override;
  void onPress(float x, float y) override;
  void onRelease(float x, float y, bool inside) override;
  bool onKey(UINT vk) override;
  float heightFor(float width) const;

  std::vector<Item> items;
  int columns;
  int selected = 0;
  float tileHeight = 40;
  float gap = 8;
  std::function<void(int)> onChange;

 private:
  Rect tile(int i) const;
  int indexAt(float x, float y) const;
  void choose(int i);
  int hover_ = -1;
  int pressed_ = -1;
};

// Records a key combination: click it, then press the keys.
class KeyField : public Widget {
 public:
  explicit KeyField(std::function<void(const std::string&)> onChange)
      : onChange(std::move(onChange)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return enabled; }
  bool wantsAllKeys() const override { return true; }
  bool onKey(UINT vk) override;
  void onKeyUp(UINT vk) override;
  void onFocus(bool gained) override;

  std::string value;  // "Ctrl+Shift+Tab"
  std::function<void(const std::string&)> onChange;

 private:
  std::wstring held_;  // modifiers held so far, while recording
  bool focused_ = false;
};

// Colour choices: the Windows accent, a few presets, and a custom colour.
class Swatches : public Widget {
 public:
  Swatches(std::vector<uint32_t> presets, std::function<void(bool system, uint32_t rgb)> onChange,
           std::function<bool(uint32_t& rgb)> pickCustom)
      : presets(std::move(presets)), onChange(std::move(onChange)),
        pickCustom(std::move(pickCustom)) {}
  void paint(Canvas& c, const PaintState& s) override;
  bool focusable() const override { return enabled; }
  void onHover(float x, float y) override;
  void onLeave() override;
  void onRelease(float x, float y, bool inside) override;
  bool onKey(UINT vk) override;

  std::vector<uint32_t> presets;
  bool system = true;
  uint32_t rgb = 0;
  Color systemAccent;
  std::function<void(bool system, uint32_t rgb)> onChange;
  std::function<bool(uint32_t& rgb)> pickCustom;  // shows a colour dialog

 private:
  int count() const { return static_cast<int>(presets.size()) + 2; }
  Rect item(int i) const;  // 0 = Windows accent, then presets, then custom
  int indexAt(float x, float y) const;
  int current() const;
  void choose(int i);
  int hover_ = -1;
  int focusIndex_ = -1;
};

}  // namespace touchi::ui
