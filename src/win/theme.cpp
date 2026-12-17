#include "win/theme.hpp"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <cmath>

namespace touchi {
namespace {

bool readDword(const wchar_t* key, const wchar_t* value, DWORD& out) {
  DWORD size = sizeof out;
  return RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_DWORD, nullptr, &out, &size) ==
         ERROR_SUCCESS;
}

int CALLBACK fontFound(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM found) {
  *reinterpret_cast<bool*>(found) = true;
  return 0;
}

bool fontInstalled(const wchar_t* family) {
  LOGFONTW lf{};
  lf.lfCharSet = DEFAULT_CHARSET;
  wcsncpy(lf.lfFaceName, family, LF_FACESIZE - 1);
  bool found = false;
  HDC dc = GetDC(nullptr);
  EnumFontFamiliesExW(dc, &lf, fontFound, reinterpret_cast<LPARAM>(&found), 0);
  ReleaseDC(nullptr, dc);
  return found;
}

}  // namespace

DWORD windowsBuild() {
  static const DWORD build = [] {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof info;
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
      if (auto fn = reinterpret_cast<RtlGetVersionFn>(
              reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))))
        fn(&info);
    }
    return info.dwBuildNumber;
  }();
  return build;
}

bool appsUseLightTheme() {
  DWORD light = 1;
  readDword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", light);
  return light != 0;
}

bool appUsesDarkTheme(Appearance choice) {
  switch (choice) {
    case Appearance::Light: return false;
    case Appearance::Dark: return true;
    case Appearance::Auto: break;
  }
  return !appsUseLightTheme();
}

void applyMenuTheme(Appearance choice) {
  // uxtheme's SetPreferredAppMode (ordinal 135) and FlushMenuThemes (136), present
  // since Windows 10 1903. Undocumented, but they are how apps get dark menus.
  if (windowsBuild() < 18362) return;
  static HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!uxtheme) return;
  using SetModeFn = int(WINAPI*)(int);
  using FlushFn = void(WINAPI*)();
  auto setMode = reinterpret_cast<SetModeFn>(
      reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135))));
  auto flush = reinterpret_cast<FlushFn>(
      reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136))));
  enum { AllowDark = 1, ForceDark = 2, ForceLight = 3 };
  const int mode = choice == Appearance::Dark    ? ForceDark
                   : choice == Appearance::Light ? ForceLight
                                                 : AllowDark;
  if (setMode) setMode(mode);
  if (flush) flush();
}

bool applyWindowTheme(HWND hwnd, bool dark, bool wantMica) {
  const BOOL darkFlag = dark ? TRUE : FALSE;
  DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof darkFlag);
  if (!wantMica || windowsBuild() < 22621) return false;
  const int backdrop = DWMSBT_MAINWINDOW;  // Mica
  if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof backdrop)))
    return false;
  const MARGINS whole{-1, -1, -1, -1};
  return SUCCEEDED(DwmExtendFrameIntoClientArea(hwnd, &whole));
}

bool systemUsesLightTheme() {
  DWORD light = 0;
  return readDword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                   L"SystemUsesLightTheme", light) &&
         light != 0;
}

COLORREF accentColor(bool onDarkSurface) {
  // AccentPalette holds eight RGBA shades from lightest to darkest. Windows
  // uses the second (Light 2) on dark surfaces and the fifth (Dark 1) on light ones.
  BYTE palette[32];
  DWORD size = sizeof palette;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                   L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &size) == ERROR_SUCCESS &&
      size >= sizeof palette) {
    const BYTE* c = palette + (onDarkSurface ? 1 : 4) * 4;
    return RGB(c[0], c[1], c[2]);
  }
  DWORD argb = 0;
  BOOL opaque = FALSE;
  if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque)))
    return RGB((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
  return onDarkSurface ? RGB(0x60, 0xCD, 0xFF) : RGB(0x00, 0x5F, 0xB8);
}

UINT dpiForMonitor(HMONITOR monitor) {
  UINT x = 96, y = 96;
  if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y))) return 96;
  return x;
}

HFONT createUiFont(UINT dpi, double points, int weight) {
  NONCLIENTMETRICSW ncm{};
  ncm.cbSize = sizeof ncm;
  LOGFONTW lf{};
  if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, dpi))
    lf = ncm.lfMessageFont;
  else
    wcscpy(lf.lfFaceName, L"Segoe UI");
  lf.lfHeight = -static_cast<LONG>(std::lround(points * dpi / 72.0));
  lf.lfWidth = 0;
  lf.lfWeight = weight;
  lf.lfQuality = CLEARTYPE_QUALITY;
  return CreateFontIndirectW(&lf);
}

const wchar_t* iconFontFamily() {
  static const wchar_t* family =
      fontInstalled(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
  return family;
}

std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::string narrow(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0,
                              nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr,
                      nullptr);
  return s;
}

}  // namespace touchi
