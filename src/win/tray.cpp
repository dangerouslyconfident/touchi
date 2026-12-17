#include "win/tray.hpp"

#include <algorithm>
#include <cwchar>

#include "win/gdiplus_inc.hpp"
#include "win/theme.hpp"

namespace touchi {

namespace {

void roundedPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
  const float d = r * 2;
  path.AddArc(x, y, d, d, 180, 90);
  path.AddArc(x + w - d, y, d, d, 270, 90);
  path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
  path.AddArc(x, y + h - d, d, d, 90, 90);
  path.CloseFigure();
}

Gdiplus::Color rgb(unsigned c, BYTE alpha = 255) {
  return Gdiplus::Color(alpha, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

}  // namespace

void drawAppIcon(Gdiplus::Graphics& g, float s, IconStyle style, bool dimmed) {
  using namespace Gdiplus;
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetPixelOffsetMode(PixelOffsetModeHalf);
  const BYTE alpha = dimmed ? 110 : 255;

  if (style == IconStyle::Colour) {
    // A touchpad with its right edge lit, in white on a rounded tile.
    const float m = s * 0.03f, tile = s - 2 * m;
    GraphicsPath back;
    roundedPath(back, m, m, tile, tile, s * 0.22f);
    LinearGradientBrush gradient(PointF(0, m), PointF(0, s - m), rgb(kBrandTop, alpha),
                                 rgb(kBrandBottom, alpha));
    g.FillPath(&gradient, &back);

    const float stroke = std::max(1.25f, s * 0.065f);
    const float x = s * 0.19f, y = s * 0.28f, w = s * 0.62f, h = s * 0.44f;
    GraphicsPath pad;
    roundedPath(pad, x, y, w, h, s * 0.1f);
    Pen outline(Color(alpha, 255, 255, 255), stroke);
    g.DrawPath(&outline, &pad);
    Pen bar(Color(alpha, 255, 255, 255), std::max(2.0f, s * 0.1f));
    bar.SetStartCap(LineCapRound);
    bar.SetEndCap(LineCapRound);
    const float bx = x + w - s * 0.15f;
    g.DrawLine(&bar, bx, y + h * 0.3f, bx, y + h * 0.7f);
    return;
  }

  // Tray: a plain glyph in the taskbar's text colour.
  const BYTE v = style == IconStyle::OnDark ? 255 : 26;
  const Color ink(alpha, v, v, v);
  const float stroke = s >= 32 ? s / 16 : 1.25f;
  const float x = s * 0.08f + stroke / 2, y = s * 0.18f + stroke / 2;
  const float w = s * 0.84f - stroke, h = s * 0.64f - stroke;
  GraphicsPath pad;
  roundedPath(pad, x, y, w, h, s * 0.12f);
  Pen outlinePen(ink, stroke);
  g.DrawPath(&outlinePen, &pad);
  Pen barPen(ink, s >= 32 ? s / 9 : 2.0f);
  barPen.SetStartCap(LineCapRound);
  barPen.SetEndCap(LineCapRound);
  const float bx = x + w - s * 0.17f;
  g.DrawLine(&barPen, bx, y + h * 0.28f, bx, y + h * 0.72f);
}

HICON createAppIcon(int sizePx, IconStyle style, bool dimmed) {
  Gdiplus::Bitmap bitmap(sizePx, sizePx, PixelFormat32bppARGB);
  {
    Gdiplus::Graphics g(&bitmap);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    drawAppIcon(g, static_cast<float>(sizePx), style, dimmed);
  }
  HICON icon = nullptr;
  bitmap.GetHICON(&icon);
  return icon;
}

TrayIcon::~TrayIcon() { remove(); }

HICON TrayIcon::makeIcon(bool dimmed) const {
  const int size = GetSystemMetrics(SM_CXSMICON);
  return createAppIcon(size, systemUsesLightTheme() ? IconStyle::OnLight : IconStyle::OnDark,
                       dimmed);
}

bool TrayIcon::add(HWND owner, UINT callbackMessage, const wchar_t* tooltip, bool dimmed) {
  remove();
  data_ = {};
  data_.cbSize = sizeof data_;
  data_.hWnd = owner;
  data_.uID = 1;
  data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
  data_.uCallbackMessage = callbackMessage;
  icon_ = makeIcon(dimmed);
  data_.hIcon = icon_;
  wcsncpy(data_.szTip, tooltip, ARRAYSIZE(data_.szTip) - 1);
  if (!Shell_NotifyIconW(NIM_ADD, &data_)) return false;
  data_.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &data_);
  added_ = true;
  return true;
}

void TrayIcon::update(const wchar_t* tooltip, bool dimmed) {
  if (!added_) return;
  HICON old = icon_;
  icon_ = makeIcon(dimmed);
  data_.hIcon = icon_;
  data_.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  wcsncpy(data_.szTip, tooltip, ARRAYSIZE(data_.szTip) - 1);
  Shell_NotifyIconW(NIM_MODIFY, &data_);
  if (old) DestroyIcon(old);
}

void TrayIcon::notify(const wchar_t* title, const wchar_t* text) {
  if (!added_) return;
  NOTIFYICONDATAW n = data_;
  n.uFlags = NIF_INFO;
  wcsncpy(n.szInfoTitle, title, ARRAYSIZE(n.szInfoTitle) - 1);
  wcsncpy(n.szInfo, text, ARRAYSIZE(n.szInfo) - 1);
  n.dwInfoFlags = NIIF_INFO;
  Shell_NotifyIconW(NIM_MODIFY, &n);
}

void TrayIcon::remove() {
  if (added_) Shell_NotifyIconW(NIM_DELETE, &data_);
  added_ = false;
  if (icon_) DestroyIcon(icon_);
  icon_ = nullptr;
}

}  // namespace touchi
