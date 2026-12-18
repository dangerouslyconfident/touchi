#include "win/pointer_guard.hpp"

namespace touchi {

PointerGuard* PointerGuard::instance_ = nullptr;

PointerGuard::~PointerGuard() { update(false, true); }

bool PointerGuard::selfTest() {
  const bool ok = hook();
  unhook();
  return ok;
}

bool PointerGuard::hook() {
  if (hook_) return true;
  instance_ = this;
  hook_ = SetWindowsHookExW(WH_MOUSE_LL, hookProc, GetModuleHandleW(nullptr), 0);
  if (!hook_) instance_ = nullptr;
  return hook_ != nullptr;
}

void PointerGuard::unhook() {
  if (hook_) UnhookWindowsHookEx(hook_);
  hook_ = nullptr;
  if (instance_ == this) instance_ = nullptr;
}

void PointerGuard::update(bool suppress, bool release) {
  if (suppress == suppress_) return;
  if (suppress) {
    if (!hook()) return;  // can't hold the cursor: it just moves as usual
    GetCursorPos(&anchor_);
    heldX_ = heldY_ = 0;
    suppress_ = true;
    return;
  }
  suppress_ = false;
  unhook();
  if (release && (heldX_ != 0 || heldY_ != 0))
    SetCursorPos(anchor_.x + heldX_, anchor_.y + heldY_);
  heldX_ = heldY_ = 0;
}

LRESULT CALLBACK PointerGuard::hookProc(int code, WPARAM wParam, LPARAM lParam) {
  PointerGuard* self = instance_;
  if (code == HC_ACTION && self && self->suppress_ && wParam == WM_MOUSEMOVE) {
    const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
    // Leave synthetic moves (from other tools, or our own replay) alone.
    if (!(info->flags & LLMHF_INJECTED)) {
      // The cursor hasn't moved since suppression began, so each blocked move
      // is the anchor plus that report's motion.
      self->heldX_ += info->pt.x - self->anchor_.x;
      self->heldY_ += info->pt.y - self->anchor_.y;
      return 1;
    }
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

}  // namespace touchi
