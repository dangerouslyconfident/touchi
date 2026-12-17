#pragma once

#include <windows.h>
#include <shellapi.h>

namespace Gdiplus {
class Graphics;
}

namespace touchi {

// The app's own colour, used for its icon in Explorer, the taskbar and the settings window.
inline constexpr unsigned kBrandTop = 0x6C78EC, kBrandBottom = 0x3D47BE;

enum class IconStyle {
  Colour,     // .exe, window and taskbar icon
  OnDark,     // white glyph for a dark taskbar
  OnLight,    // dark glyph for a light taskbar
};

// The app icon, a touchpad with a highlighted edge, drawn at any size.
void drawAppIcon(Gdiplus::Graphics& g, float sizePx, IconStyle style, bool dimmed = false);
HICON createAppIcon(int sizePx, IconStyle style, bool dimmed = false);

class TrayIcon {
 public:
  ~TrayIcon();
  // Adds the icon; clicks arrive at `owner` as `callbackMessage`
  // (NOTIFYICON_VERSION_4: LOWORD(lParam) is the event).
  bool add(HWND owner, UINT callbackMessage, const wchar_t* tooltip, bool dimmed);
  void update(const wchar_t* tooltip, bool dimmed);  // also picks up taskbar theme changes
  void notify(const wchar_t* title, const wchar_t* text);
  void remove();

 private:
  HICON makeIcon(bool dimmed) const;

  NOTIFYICONDATAW data_{};
  HICON icon_ = nullptr;
  bool added_ = false;
};

}  // namespace touchi
