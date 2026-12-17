#pragma once

#include <windows.h>
#include <d2d1.h>

#include "core/settings.hpp"
#include "win/app_messages.hpp"
#include "win/popup_render.hpp"
#include "win/ui/canvas.hpp"

namespace touchi {

// The popup that shows what a swipe is doing. Click-through, never takes
// focus, drawn per PopupSettings on the screen the pointer is on.
class Osd {
 public:
  ~Osd();
  bool create(HINSTANCE instance);
  // `appDark` is the app's resolved theme, which the popup follows on Auto.
  void configure(const PopupSettings& settings, bool appDark);
  void show(const OsdInfo& info);
  void hide();

 private:
  static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  void tick();
  void place();
  void render();
  void present();
  void freeBitmap();

  HWND hwnd_ = nullptr;
  PopupSettings settings_;
  PopupLook look_;
  OsdInfo info_;
  UINT dpi_ = 96;
  POINT pos_{};
  SIZE size_{};
  HDC memDc_ = nullptr;
  HBITMAP bitmap_ = nullptr;
  HGDIOBJ oldBitmap_ = nullptr;
  ui::Com<ID2D1DCRenderTarget> target_;
  bool visible_ = false;
  float alpha_ = 0;          // 0..1, eased towards 1 while showing and 0 after
  ULONGLONG visibleUntil_ = 0;
  ULONGLONG lastTick_ = 0;
};

}  // namespace touchi
