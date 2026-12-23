#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <thread>

#include "core/gesture.hpp"
#include "core/gesture_actions.hpp"
#include "win/foreground.hpp"
#include "win/pointer_guard.hpp"
#include "win/touchpad.hpp"

namespace touchi {

class ActionWorker;

// Runs everything latency-sensitive on one dedicated thread: raw touchpad
// input, the gesture engine and the cursor-holding mouse hook. Kept apart from
// the UI thread so dragging windows or opening menus never delays the hook.
class InputService {
 public:
  InputService(HWND ui, ActionWorker& worker);
  ~InputService();

  bool start(const Settings& settings);  // false if raw input or the hook is unavailable
  void stop();
  void applySettings(const Settings& settings);
  // While on, posts WM_TOUCHI_LIVE frames to the UI for the settings window's live view.
  void setLiveView(bool on) { live_ = on; }

 private:
  struct Pad {
    GestureEngine engine;
    const EdgeSet* edges = nullptr;  // in settings_: the main edges or an app profile's
    bool down = false;               // something was touching in the last frame
  };

  static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  LRESULT handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  void run(Settings initial);
  void onFrame(const TouchpadInfo& info, const TouchFrame& frame);
  void pickEdges(Pad& pad);
  void prepare(const Pad& pad);
  void apply(const EngineResult& result, const TouchpadInfo& info, Pad& pad);
  void onEvent(const GestureEvent& event, const TouchpadInfo& info, Pad& pad);
  void announcePad();
  void postLive(const TouchpadInfo& info, const TouchFrame& frame, const GestureEngine& engine);
  void watchKeyboard();

  HWND ui_;
  ActionWorker& worker_;
  std::thread thread_;
  std::atomic<HWND> hwnd_{nullptr};
  std::atomic<bool> live_{false};

  std::mutex startMutex_;
  std::condition_variable startCv_;
  bool startDone_ = false;
  bool startOk_ = false;

  // Owned by the input thread.
  Settings settings_;
  TouchpadReader reader_;
  PointerGuard guard_;
  std::map<HANDLE, Pad> pads_;
  HANDLE guardOwner_ = nullptr;  // touchpad whose gesture is holding the cursor
  GestureActions actions_;
  ForegroundApp foreground_;
  bool watchingKeyboard_ = false;
  double lastTypingMs_ = -1e18;
  double lastScrollMs_ = -1e18;  // when a scroll last ended: it may still be gliding
  ULONGLONG lastLivePost_ = 0;
  bool lastLiveEmpty_ = true;
  GestureEngine::State lastLiveState_ = GestureEngine::State::Idle;
};

}  // namespace touchi
