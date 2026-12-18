#pragma once

#include <windows.h>

namespace touchi {

// Holds the cursor still while a finger is on an edge, using a low-level mouse
// hook. Touchpad reports can be read but not blocked, so the cursor motion
// Windows makes from them is swallowed here instead. If the touch turns out to
// be an ordinary cursor move, the swallowed motion is given back so nothing is
// lost.
//
// The hook is only installed while it's holding the cursor. The rest of the
// time every mouse movement on the system goes straight past touchi, and a hook
// Windows dropped for being slow is simply put back on the next edge touch.
//
// update and the hook itself run on the same thread, which must pump messages
// promptly: Windows drops hooks that keep it waiting.
class PointerGuard {
 public:
  ~PointerGuard();
  // Checks that Windows allows the hook at all.
  bool selfTest();

  // suppress: hold the cursor from now on. When suppression ends, release
  // decides whether the held-back motion is replayed or dropped.
  void update(bool suppress, bool release);
  bool suppressing() const { return suppress_; }

 private:
  static LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam);
  static PointerGuard* instance_;
  bool hook();
  void unhook();

  HHOOK hook_ = nullptr;
  bool suppress_ = false;
  POINT anchor_{};
  long heldX_ = 0;
  long heldY_ = 0;
};

}  // namespace touchi
