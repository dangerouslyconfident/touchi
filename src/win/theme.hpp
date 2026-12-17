#pragma once

#include <windows.h>

#include <string>

#include "core/settings.hpp"

namespace touchi {

// Light or dark taskbar and flyouts (Settings > Personalization > Colors).
bool systemUsesLightTheme();
// Light or dark apps: the other half of the same Windows setting.
bool appsUseLightTheme();
// The app's own choice, with Auto meaning "whatever Windows apps use".
bool appUsesDarkTheme(Appearance choice);
// Makes the tray menu and other system-drawn menus follow the app's theme.
void applyMenuTheme(Appearance choice);
// Dark or light title bar, and Mica behind the whole window where Windows
// supports it (Windows 11 22H2 and later). Returns true if Mica is on, in which
// case the window should paint its background transparent.
bool applyWindowTheme(HWND hwnd, bool dark, bool wantMica);
DWORD windowsBuild();
// The user's accent colour, in the shade Windows uses on a dark or light surface.
COLORREF accentColor(bool onDarkSurface);

UINT dpiForMonitor(HMONITOR monitor);
inline int scaled(int px, UINT dpi) { return MulDiv(px, static_cast<int>(dpi), 96); }

// The system UI font (Segoe UI on Windows 10/11) at a point size and weight.
HFONT createUiFont(UINT dpi, double points, int weight = FW_NORMAL);
// "Segoe Fluent Icons" on Windows 11, "Segoe MDL2 Assets" on Windows 10.
const wchar_t* iconFontFamily();

std::wstring widen(const std::string& s);
std::string narrow(const std::wstring& s);

}  // namespace touchi
