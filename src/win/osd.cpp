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
  if (visible_) {
    place();
    render();
    present();
  }
}

void Osd::show(const OsdInfo& info) {
  if (!hwnd_) return;
  info_ = info;
  place();
  render();
  const ULONGLONG now = GetTickCount64();
  visibleUntil_ = now + static_cast<ULONGLONG>(settings_.hideAfterSeconds * 1000);
  if (!visible_) {
    alpha_ = 0;
    lastTick_ = now;
    visible_ = true;
    present();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetTimer(hwnd_, kFrameTimer, 15, nullptr);
  } else {
    present();
  }
  SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Osd::hide() {
  if (!hwnd_) return;
  KillTimer(hwnd_, kFrameTimer);
  ShowWindow(hwnd_, SW_HIDE);
  visible_ = false;
  alpha_ = 0;
}

void Osd::tick() {
  const ULONGLONG now = GetTickCount64();
  const float dt = static_cast<float>(now - lastTick_);
  lastTick_ = now;
  if (now < visibleUntil_) {
    alpha_ = std::min(1.0f, alpha_ + dt / kFadeInMs);
  } else {
    alpha_ -= dt / kFadeOutMs;
    if (alpha_ <= 0) {
      hide();
      return;
    }
  }
  present();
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
  dpi_ = dpiForMonitor(monitor);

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
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(ui::d2dFactory()->CreateDCRenderTarget(&props, target_.put()))) return;
  }
  const RECT bounds{0, 0, size_.cx, size_.cy};
  if (FAILED(target_->BindDC(memDc_, &bounds))) return;
  target_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
  target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  target_->BeginDraw();
  target_->SetTransform(D2D1::IdentityMatrix());
  target_->Clear(D2D1::ColorF(0, 0, 0, 0));
  {
    ui::Canvas canvas(target_.get());
    const float px = dpi_ / 96.0f;
    const float scale = static_cast<float>(settings_.sizePercent / 100.0);
    const float shadow = std::ceil(kPopupShadow * scale * px) / px;
    const ui::Rect body{shadow, shadow, size_.cx / px - 2 * shadow, size_.cy / px - 2 * shadow};
    drawPopup(canvas, body, look_, info_, true);
  }
  if (target_->EndDraw() == D2DERR_RECREATE_TARGET) target_.reset();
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
