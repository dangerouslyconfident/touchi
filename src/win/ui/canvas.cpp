#include "win/ui/canvas.hpp"

#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <tuple>

namespace touchi::ui {
namespace {

bool hasFamily(const wchar_t* name) {
  Com<IDWriteFontCollection> fonts;
  if (FAILED(dwriteFactory()->GetSystemFontCollection(fonts.put(), FALSE))) return false;
  UINT32 index = 0;
  BOOL exists = FALSE;
  return SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists;
}

// Windows 11 ships Segoe UI Variable, with optical sizes for text and for headings.
const wchar_t* familyFor(Font font) {
  static const wchar_t* text =
      hasFamily(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
  static const wchar_t* display =
      hasFamily(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : L"Segoe UI";
  static const wchar_t* icon =
      hasFamily(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
  switch (font) {
    case Font::Text: return text;
    case Font::Display: return display;
    case Font::Icon: return icon;
  }
  return text;
}

}  // namespace

ID2D1Factory* d2dFactory() {
  static ID2D1Factory* factory = [] {
    ID2D1Factory* f = nullptr;
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                      reinterpret_cast<void**>(&f));
    return f;
  }();
  return factory;
}

IDWriteFactory* dwriteFactory() {
  static IDWriteFactory* factory = [] {
    IDWriteFactory* f = nullptr;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(&f));
    return f;
  }();
  return factory;
}

IDWriteTextFormat* textFormat(const TextStyle& style) {
  using Key = std::tuple<int, int, int, int, int, bool>;
  static std::mutex mutex;
  static std::map<Key, Com<IDWriteTextFormat>> cache;

  const Key key{static_cast<int>(style.font), static_cast<int>(std::lround(style.size * 100)),
                static_cast<int>(style.weight), static_cast<int>(style.align),
                static_cast<int>(style.valign), style.wrap};
  std::lock_guard lock(mutex);
  auto it = cache.find(key);
  if (it != cache.end()) return it->second.get();

  Com<IDWriteTextFormat> format;
  dwriteFactory()->CreateTextFormat(familyFor(style.font), nullptr, style.weight,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    style.size, L"", format.put());
  if (!format) return nullptr;
  const DWRITE_TEXT_ALIGNMENT align[] = {DWRITE_TEXT_ALIGNMENT_LEADING,
                                         DWRITE_TEXT_ALIGNMENT_CENTER,
                                         DWRITE_TEXT_ALIGNMENT_TRAILING};
  const DWRITE_PARAGRAPH_ALIGNMENT valign[] = {DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                                               DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                               DWRITE_PARAGRAPH_ALIGNMENT_FAR};
  format->SetTextAlignment(align[static_cast<int>(style.align)]);
  format->SetParagraphAlignment(valign[static_cast<int>(style.valign)]);
  format->SetWordWrapping(style.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
  if (!style.wrap) {
    Com<IDWriteInlineObject> ellipsis;
    dwriteFactory()->CreateEllipsisTrimmingSign(format.get(), ellipsis.put());
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    format->SetTrimming(&trimming, ellipsis.get());
  }
  IDWriteTextFormat* raw = format.get();
  cache.emplace(key, std::move(format));
  return raw;
}

bool renderToPng(const std::wstring& path, UINT widthPx, UINT heightPx, float dpi,
                 const std::function<void(ID2D1RenderTarget*)>& draw) {
  Com<IWICImagingFactory> wic;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IWICImagingFactory, reinterpret_cast<void**>(wic.put()))))
    return false;
  Com<IWICBitmap> bitmap;
  if (FAILED(wic->CreateBitmap(widthPx, heightPx, GUID_WICPixelFormat32bppPBGRA,
                               WICBitmapCacheOnLoad, bitmap.put())))
    return false;
  Com<ID2D1RenderTarget> target;
  const auto props = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_SOFTWARE,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
  if (FAILED(d2dFactory()->CreateWicBitmapRenderTarget(bitmap.get(), props, target.put())))
    return false;
  draw(target.get());

  Com<IWICStream> stream;
  Com<IWICBitmapEncoder> encoder;
  Com<IWICBitmapFrameEncode> frame;
  if (FAILED(wic->CreateStream(stream.put())) ||
      FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
      FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) ||
      FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) ||
      FAILED(encoder->CreateNewFrame(frame.put(), nullptr)) || FAILED(frame->Initialize(nullptr)) ||
      FAILED(frame->WriteSource(bitmap.get(), nullptr)) || FAILED(frame->Commit()) ||
      FAILED(encoder->Commit()))
    return false;
  return true;
}

Canvas::Canvas(ID2D1RenderTarget* target) : rt_(target) {
  rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), brush_.put());
}

ID2D1SolidColorBrush* Canvas::brush(Color c) {
  brush_->SetColor(c.d2d());
  return brush_.get();
}

void Canvas::clear(Color c) { rt_->Clear(c.d2d()); }

void Canvas::fillRect(const Rect& r, Color c) {
  if (c.a <= 0) return;
  rt_->FillRectangle(r.d2d(), brush(c));
}

void Canvas::fillRound(const Rect& r, float radius, Color c) {
  if (c.a <= 0 || r.w <= 0 || r.h <= 0) return;
  radius = std::min({radius, r.w / 2, r.h / 2});
  rt_->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), radius, radius), brush(c));
}

void Canvas::strokeRound(const Rect& r, float radius, Color c, float width) {
  if (c.a <= 0 || r.w <= width || r.h <= width) return;
  const Rect in = r.inset(width / 2);
  radius = std::max(0.0f, std::min({radius - width / 2, in.w / 2, in.h / 2}));
  rt_->DrawRoundedRectangle(D2D1::RoundedRect(in.d2d(), radius, radius), brush(c), width);
}

void Canvas::fillCircle(float cx, float cy, float radius, Color c) {
  if (c.a <= 0 || radius <= 0) return;
  rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush(c));
}

void Canvas::strokeCircle(float cx, float cy, float radius, Color c, float width) {
  if (c.a <= 0 || radius <= 0) return;
  rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush(c), width);
}

void Canvas::line(float x0, float y0, float x1, float y1, Color c, float width, bool roundCaps) {
  if (c.a <= 0) return;
  static ID2D1StrokeStyle* round = [] {
    ID2D1StrokeStyle* s = nullptr;
    d2dFactory()->CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                    D2D1_CAP_STYLE_ROUND),
        nullptr, 0, &s);
    return s;
  }();
  rt_->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), brush(c), width,
                roundCaps ? round : nullptr);
}

void Canvas::fillGradient(const Rect& r, float radius, Color from, Color to, bool vertical) {
  const D2D1_GRADIENT_STOP stops[2] = {{0, from.d2d()}, {1, to.d2d()}};
  Com<ID2D1GradientStopCollection> collection;
  if (FAILED(rt_->CreateGradientStopCollection(stops, 2, collection.put()))) return;
  Com<ID2D1LinearGradientBrush> gradient;
  const D2D1_POINT_2F end = vertical ? D2D1::Point2F(r.x, r.bottom()) : D2D1::Point2F(r.right(), r.bottom());
  if (FAILED(rt_->CreateLinearGradientBrush(
          D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.x, r.y), end), collection.get(),
          gradient.put())))
    return;
  radius = std::min({radius, r.w / 2, r.h / 2});
  rt_->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), radius, radius), gradient.get());
}

void Canvas::shadow(const Rect& r, float radius, float spread, float strength) {
  if (spread <= 0 || strength <= 0) return;
  // Rings growing outward and fading, nudged down as if lit from above.
  const int rings = std::clamp(static_cast<int>(spread * 1.5f), 4, 24);
  const float ringWidth = spread / rings;
  const Rect base = r.offset(0, spread * 0.25f);
  for (int i = 0; i < rings; ++i) {
    const float d = (i + 0.5f) * ringWidth;
    const float t = 1.0f - static_cast<float>(i) / rings;
    const Rect ring{base.x - d, base.y - d, base.w + 2 * d, base.h + 2 * d};
    const float rr = radius + d;
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(ring.d2d(), rr, rr),
                              brush(Color{0, 0, 0, strength * t * t / rings * 3.0f}),
                              ringWidth + 0.5f);
  }
}

void Canvas::text(std::wstring_view s, const Rect& r, const TextStyle& style, Color c) {
  if (s.empty() || c.a <= 0) return;
  IDWriteTextFormat* format = textFormat(style);
  if (!format) return;
  rt_->DrawText(s.data(), static_cast<UINT32>(s.size()), format, r.d2d(), brush(c),
                D2D1_DRAW_TEXT_OPTIONS_NONE);
}

void Canvas::glyph(wchar_t g, const Rect& r, float size, Color c) {
  TextStyle style;
  style.size = size;
  style.font = Font::Icon;
  style.align = Align::Center;
  style.valign = Align::Center;
  text(std::wstring_view(&g, 1), r, style, c);
}

D2D1_SIZE_F Canvas::measure(std::wstring_view s, const TextStyle& style, float maxWidth) {
  return measureText(s, style, maxWidth);
}

D2D1_SIZE_F measureText(std::wstring_view s, const TextStyle& style, float maxWidth) {
  IDWriteTextFormat* format = textFormat(style);
  Com<IDWriteTextLayout> layout;
  if (!format || FAILED(dwriteFactory()->CreateTextLayout(s.data(), static_cast<UINT32>(s.size()),
                                                         format, maxWidth, 100000, layout.put())))
    return {0, 0};
  DWRITE_TEXT_METRICS m{};
  layout->GetMetrics(&m);
  return {m.widthIncludingTrailingWhitespace, m.height};
}

void Canvas::pushClip(const Rect& r) { rt_->PushAxisAlignedClip(r.d2d(), D2D1_ANTIALIAS_MODE_ALIASED); }

void Canvas::popClip() { rt_->PopAxisAlignedClip(); }

void Canvas::pushRoundClip(const Rect& r, float radius, float opacity) {
  Com<ID2D1RoundedRectangleGeometry> shape;
  d2dFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(r.d2d(), radius, radius),
                                               shape.put());
  rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), shape.get(),
                                       D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                       D2D1::IdentityMatrix(), opacity),
                 nullptr);
  masks_.push_back(std::move(shape));
}

void Canvas::popLayer() {
  rt_->PopLayer();
  if (!masks_.empty()) masks_.pop_back();
}

}  // namespace touchi::ui
