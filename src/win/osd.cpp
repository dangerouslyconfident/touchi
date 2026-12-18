#include "win/osd.hpp"

#include <algorithm>
#include <cmath>

#include "win/theme.hpp"

namespace touchi {
namespace {

constexpr UINT_PTR kFrameTimer = 1;
constexpr float kFadeInMs = 90;
constexpr float kFadeOutMs = 220;
constexpr float kScreenMargin = 24;  // DIPs between the popup and the screen edge
constexpr double kFrameMs = 15;  // about one screen refresh: the most it redraws

double nowMs() {
  static const double msPerTick = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 1000.0 / static_cast<double>(f.QuadPart);
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return static_cast<double>(t.QuadPart) * msPerTick;
}

// Whether two reports would look the same on screen.
bool looksSame(const OsdInfo& a, const OsdInfo& b) {
  return a.action == b.action && a.edge == b.edge && a.available == b.available &&
         a.muted == b.muted && a.steps == b.steps && std::fabs(a.level - b.level) < 0.0005;
}

}  // namespace

Osd::~Osd() {
  if (hwnd_) DestroyWindow(hwnd_);
  freeBitmap();
}

bool Osd::create(HINSTANCE instance) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = wndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"TouchiOsd";
  RegisterClassExW(&wc);
  hwnd_ = CreateWindowExW(
      WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
      wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
  look_ = popupLook(settings_, true);
  return hwnd_ != nullptr;
}

void Osd::configure(const PopupSettings& settings, bool appDark) {
  settings_ = settings;
  look_ = popupLook(settings, appDark);
  frame_.reset();
  if (visible_) {
    dirty_ = true;
    lastDraw_ = -1e9;  // now, not at the next frame
    draw(nowMs());
    present();
  }
}

void Osd::show(const OsdInfo& info) {
  if (!hwnd_) return;
  const double now = nowMs();
  if (info.cancelled) {  // fade out now
    if (visible_) {
      visibleUntil_ = now;
      schedule(now);
    }
    return;
  }
  visibleUntil_ = now + settings_.hideAfterSeconds * 1000;
  if (!visible_) {
    info_ = info;
    dirty_ = true;
    lastDraw_ = -1e9;
    draw(now);
    alpha_ = 0;
    lastTick_ = now;
    visible_ = true;
    present();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    schedule(now);
    return;
  }
  if (!looksSame(info, info_)) {
    info_ = info;
    dirty_ = true;
    draw(now);  // now, or by the timer if a frame was drawn very recently
    if (!dirty_) present();
  }
  schedule(now);
}

void Osd::hide() {
  if (!hwnd_) return;
  KillTimer(hwnd_, kFrameTimer);
  timerDue_ = 0;
  ShowWindow(hwnd_, SW_HIDE);
  visible_ = false;
  dirty_ = false;
  alpha_ = 0;
}

// Draws if there's something new and the last frame isn't too recent.
void Osd::draw(double now) {
  if (!dirty_ || now - lastDraw_ < kFrameMs) return;
  place();
  render();
  dirty_ = false;
  lastDraw_ = now;
}

// Ticks once a frame while fading or with a draw pending; otherwise sleeps
// until it's time to fade out.
void Osd::schedule(double now) {
  if (!visible_) return;
  double due;
  if (dirty_) due = std::max(now, lastDraw_ + kFrameMs);
  else if (now >= visibleUntil_ || alpha_ < 1) due = now + kFrameMs;
  else due = visibleUntil_;
  if (timerDue_ != 0 && timerDue_ <= due) return;  // already fires soon enough
  timerDue_ = due;
  SetTimer(hwnd_, kFrameTimer, std::max<UINT>(USER_TIMER_MINIMUM, static_cast<UINT>(std::ceil(due - now))),
           nullptr);
}

void Osd::tick() {
  const double now = nowMs();
  // At most two frames' worth: after the long wait while fully shown, the fade
  // out must still start from the beginning.
  const float dt = static_cast<float>(std::min(now - lastTick_, 2 * kFrameMs));
  lastTick_ = now;
  timerDue_ = 0;
  KillTimer(hwnd_, kFrameTimer);
  const bool wasDirty = dirty_;
  draw(now);
  bool changed = wasDirty && !dirty_;
  if (now < visibleUntil_) {
    if (alpha_ < 1) {
      alpha_ = std::min(1.0f, alpha_ + dt / kFadeInMs);
      changed = true;
    }
  } else {
    alpha_ -= dt / kFadeOutMs;
    if (alpha_ <= 0) {
      hide();
      return;
    }
    changed = true;
  }
  if (changed) present();
  schedule(now);
}

LRESULT CALLBACK Osd::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<Osd*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && msg == WM_TIMER && wParam == kFrameTimer) {
    self->tick();
    return 0;
  }
  if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
  if (msg == WM_NCDESTROY && self) self->hwnd_ = nullptr;
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void Osd::place() {
  POINT cursor{};
  GetCursorPos(&cursor);
  HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(monitor, &mi);
  const UINT dpi = dpiForMonitor(monitor);
  if (dpi != dpi_) frame_.reset();
  dpi_ = dpi;

  const float px = dpi_ / 96.0f;
  const float scale = static_cast<float>(settings_.sizePercent / 100.0);
  const D2D1_SIZE_F body = popupSize(look_, info_);
  const int shadow = static_cast<int>(std::ceil(kPopupShadow * scale * px));
  const int w = static_cast<int>(std::lround(body.width * scale * px));
  const int h = static_cast<int>(std::lround(body.height * scale * px));
  const SIZE size{w + 2 * shadow, h + 2 * shadow};

  const PopupPosition where =
      settings_.followEdge ? positionForEdge(info_.edge) : settings_.position;
  const int col = static_cast<int>(where) % 3, row = static_cast<int>(where) / 3;
  const RECT& work = mi.rcWork;
  const int margin = static_cast<int>(std::lround(kScreenMargin * px));
  const int x = col == 0   ? work.left + margin
                : col == 1 ? (work.left + work.right - w) / 2
                           : work.right - margin - w;
  const int y = row == 0   ? work.top + margin
                : row == 1 ? (work.top + work.bottom - h) / 2
                           : work.bottom - margin - h;
  pos_ = {x - shadow, y - shadow};

  if (size.cx == size_.cx && size.cy == size_.cy && bitmap_) return;
  freeBitmap();
  size_ = size;
  bound_ = false;
  frame_.reset();
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = size_.cx;
  bi.bmiHeader.biHeight = -size_.cy;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  bitmap_ = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  memDc_ = CreateCompatibleDC(nullptr);
  oldBitmap_ = SelectObject(memDc_, bitmap_);
}

void Osd::freeBitmap() {
  if (memDc_) {
    SelectObject(memDc_, oldBitmap_);
    DeleteDC(memDc_);
  }
  if (bitmap_) DeleteObject(bitmap_);
  memDc_ = nullptr;
  bitmap_ = nullptr;
}

void Osd::render() {
  if (!memDc_) return;
  if (!target_) {
    // Software: drawing on the CPU straight into the bitmap is cheaper than the
    // GPU for something this small, which would have to copy every frame back
    // for UpdateLayeredWindow.
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(ui::d2dFactory()->CreateDCRenderTarget(&props, target_.put()))) return;
    bound_ = false;
    frame_.reset();
  }
  if (!bound_) {  // binding is costly: only when the bitmap is new
    const RECT bounds{0, 0, size_.cx, size_.cy};
    if (FAILED(target_->BindDC(memDc_, &bounds))) return;
    bound_ = true;
  }
  target_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
  target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  const float px = dpi_ / 96.0f;
  const float scale = static_cast<float>(settings_.sizePercent / 100.0);
  const float shadow = std::ceil(kPopupShadow * scale * px) / px;
  const D2D1_SIZE_F dips{size_.cx / px, size_.cy / px};
  const ui::Rect body{shadow, shadow, dips.width - 2 * shadow, dips.height - 2 * shadow};

  if (!frame_) {
    ui::Com<ID2D1BitmapRenderTarget> frameTarget;
    const D2D1_SIZE_U pixels{static_cast<UINT32>(size_.cx), static_cast<UINT32>(size_.cy)};
    if (SUCCEEDED(target_->CreateCompatibleRenderTarget(&dips, &pixels, nullptr,
                                                        D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE,
                                                        frameTarget.put()))) {
      frameTarget->BeginDraw();
      frameTarget->Clear(D2D1::ColorF(0, 0, 0, 0));
      {
        ui::Canvas canvas(frameTarget.get());
        drawPopupFrame(canvas, body, look_, info_, true);
      }
      if (SUCCEEDED(frameTarget->EndDraw())) frameTarget->GetBitmap(frame_.put());
    }
  }

  target_->BeginDraw();
  target_->SetTransform(D2D1::IdentityMatrix());
  target_->Clear(D2D1::ColorF(0, 0, 0, 0));
  {
    ui::Canvas canvas(target_.get());
    if (frame_)
      target_->DrawBitmap(frame_.get(), D2D1::RectF(0, 0, dips.width, dips.height), 1,
                          D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    else
      drawPopupFrame(canvas, body, look_, info_, true);
    drawPopupContent(canvas, body, look_, info_);
  }
  if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
    target_.reset();
    frame_.reset();
  }
}

void Osd::present() {
  if (!memDc_) return;
  HDC screen = GetDC(nullptr);
  POINT source{0, 0};
  const BYTE alpha = static_cast<BYTE>(std::lround(std::clamp(alpha_, 0.0f, 1.0f) * 255));
  BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
  UpdateLayeredWindow(hwnd_, screen, &pos_, &size_, memDc_, &source, 0, &blend, ULW_ALPHA);
  ReleaseDC(nullptr, screen);
}

}  // namespace touchi
