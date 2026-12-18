#pragma once

// Draws the popup that follows a swipe. Shared by the real on-screen popup and
// the previews in the settings window, so what you pick is what you get.
#include "core/settings.hpp"
#include "win/app_messages.hpp"
#include "win/ui/canvas.hpp"

namespace touchi {

struct PopupLook {
  PopupStyle style = PopupStyle::Bar;
  bool dark = true;
  ui::Color accent;
  float opacity = 1;  // of the background
  bool showValue = true;
};

// Resolves the settings' theme and accent; `appDark` is the app's own theme.
PopupLook popupLook(const PopupSettings& settings, bool appDark);
// The popup's size in DIPs at 100%, without its shadow.
D2D1_SIZE_F popupSize(const PopupLook& look, const OsdInfo& info);
// Room left around the popup for its shadow, in DIPs at 100%.
inline constexpr float kPopupShadow = 16;
// Draws the popup to fill `r`, which should have popupSize's proportions.
void drawPopup(ui::Canvas& c, const ui::Rect& r, const PopupLook& look, const OsdInfo& info,
               bool shadow);
// The two halves of drawPopup: the frame (shadow, background, border) only
// changes with the look and size, so the on-screen popup draws it once and
// reuses it, redrawing only the content as the level changes.
void drawPopupFrame(ui::Canvas& c, const ui::Rect& r, const PopupLook& look, const OsdInfo& info,
                    bool shadow);
void drawPopupContent(ui::Canvas& c, const ui::Rect& r, const PopupLook& look,
                      const OsdInfo& info);

// Segoe Fluent Icons glyph for what the popup shows.
wchar_t popupGlyph(const OsdInfo& info);
wchar_t actionGlyph(Action a);

}  // namespace touchi
