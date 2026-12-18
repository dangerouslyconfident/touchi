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
//
// Kept cheap: it redraws at most once per screen refresh however fast the
// touchpad reports, skips redraws that wouldn't change what's shown, and its
// timer only ticks quickly while it's fading.
class Osd {
 public:
  ~Osd();
  bool create(HINSTANCE instance);
  // `appDark` is the app's resolved theme, which the popup follows on Auto.
  void configure(const PopupSettings& settings, bool appDark);
  void show(const OsdInfo& info);
  void hide();
  bool visible() const { return visible_; }

 private:
  static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  void tick();
  void schedule(double now);
  void draw(double now);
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
  bool bound_ = false;          // target_ is bound to memDc_ at its current size
  ui::Com<ID2D1Bitmap> frame_;  // shadow, background and border, drawn once per look and size
  // Times in milliseconds on a precise steady clock.
  bool visible_ = false;
  bool dirty_ = false;       // info_ changed since the last draw
  float alpha_ = 0;          // 0..1, eased towards 1 while showing and 0 after
  double visibleUntil_ = 0;
  double lastTick_ = 0;
  double lastDraw_ = -1e9;
  double timerDue_ = 0;      // when the frame timer fires next; 0 = not running
};

}  // namespace touchi
