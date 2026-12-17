#pragma once

// A thin layer over Direct2D and DirectWrite for the settings window and the
// popup: rectangles in DIPs, colours with alpha, cached text formats.
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace touchi::ui {

// A minimal owning COM pointer.
template <typename T>
class Com {
 public:
  Com() = default;
  Com(const Com&) = delete;
  Com& operator=(const Com&) = delete;
  Com(Com&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  Com& operator=(Com&& o) noexcept {
    if (this != &o) {
      reset();
      p_ = o.p_;
      o.p_ = nullptr;
    }
    return *this;
  }
  ~Com() { reset(); }
  void reset() {
    if (p_) p_->Release();
    p_ = nullptr;
  }
  T* get() const { return p_; }
  T* operator->() const { return p_; }
  T** put() {
    reset();
    return &p_;
  }
  explicit operator bool() const { return p_ != nullptr; }

 private:
  T* p_ = nullptr;
};

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;

  float right() const { return x + w; }
  float bottom() const { return y + h; }
  float cx() const { return x + w / 2; }
  float cy() const { return y + h / 2; }
  bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
  Rect inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
  Rect inset(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
  Rect offset(float dx, float dy) const { return {x + dx, y + dy, w, h}; }
  D2D1_RECT_F d2d() const { return D2D1::RectF(x, y, x + w, y + h); }
};

struct Color {
  float r = 0, g = 0, b = 0, a = 1;

  static Color rgb(uint32_t rgb, float alpha = 1) {  // 0xRRGGBB
    return {((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f,
            alpha};
  }
  static Color ref(COLORREF c, float alpha = 1) {
    return {GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, alpha};
  }
  Color alpha(float a2) const { return {r, g, b, a2}; }
  Color fade(float factor) const { return {r, g, b, a * factor}; }
  Color mix(Color o, float t) const {
    return {r + (o.r - r) * t, g + (o.g - g) * t, b + (o.b - b) * t, a + (o.a - a) * t};
  }
  // Perceived lightness, 0..1.
  float luminance() const { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
  D2D1_COLOR_F d2d() const { return D2D1::ColorF(r, g, b, a); }
};

enum class Font { Text, Display, Icon };
enum class Align { Start, Center, End };

struct TextStyle {
  float size = 14;
  DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_REGULAR;
  Font font = Font::Text;
  Align align = Align::Start;
  Align valign = Align::Center;
  bool wrap = false;  // otherwise one line, trimmed with an ellipsis
};

inline TextStyle textStyle(float size, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_REGULAR,
                           Align align = Align::Start) {
  TextStyle s;
  s.size = size;
  s.weight = weight;
  s.align = align;
  return s;
}

// Process-wide factories, created on first use and kept for the life of the process.
ID2D1Factory* d2dFactory();
IDWriteFactory* dwriteFactory();
IDWriteTextFormat* textFormat(const TextStyle& style);
// Width and height of a single line, or of wrapped text when maxWidth is given.
D2D1_SIZE_F measureText(std::wstring_view s, const TextStyle& style, float maxWidth = 100000);

// Renders off screen into a PNG file: for screenshots and tests. COM must be
// initialised on this thread. `draw` gets a target with the DPI already set.
bool renderToPng(const std::wstring& path, UINT widthPx, UINT heightPx, float dpi,
                 const std::function<void(ID2D1RenderTarget*)>& draw);

// Draws onto a render target someone else owns. Coordinates are in DIPs:
// set the target's DPI to match the screen.
class Canvas {
 public:
  explicit Canvas(ID2D1RenderTarget* target);
  ID2D1RenderTarget* target() const { return rt_; }

  void clear(Color c);
  void fillRect(const Rect& r, Color c);
  void fillRound(const Rect& r, float radius, Color c);
  // A stroke that stays inside `r`.
  void strokeRound(const Rect& r, float radius, Color c, float width = 1);
  void fillCircle(float cx, float cy, float radius, Color c);
  void strokeCircle(float cx, float cy, float radius, Color c, float width = 1);
  void line(float x0, float y0, float x1, float y1, Color c, float width, bool roundCaps = true);
  void fillGradient(const Rect& r, float radius, Color from, Color to, bool vertical);
  // A soft shadow around a rounded rectangle, drawn as layered translucent outlines.
  void shadow(const Rect& r, float radius, float spread, float strength);

  void text(std::wstring_view s, const Rect& r, const TextStyle& style, Color c);
  void glyph(wchar_t g, const Rect& r, float size, Color c);
  // Width and height of a single line, or of wrapped text when maxWidth is given.
  D2D1_SIZE_F measure(std::wstring_view s, const TextStyle& style, float maxWidth = 100000);

  void pushClip(const Rect& r);
  void popClip();
  void pushRoundClip(const Rect& r, float radius, float opacity = 1);
  void popLayer();

  void setTransform(const D2D1_MATRIX_3X2_F& m) { rt_->SetTransform(m); }
  D2D1_MATRIX_3X2_F transform() const {
    D2D1_MATRIX_3X2_F m;
    rt_->GetTransform(&m);
    return m;
  }

 private:
  ID2D1SolidColorBrush* brush(Color c);

  ID2D1RenderTarget* rt_;
  Com<ID2D1SolidColorBrush> brush_;
  std::vector<Com<ID2D1RoundedRectangleGeometry>> masks_;  // until their layers are popped
};

}  // namespace touchi::ui
