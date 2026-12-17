#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <thread>

#include "core/gesture.hpp"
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
  static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  LRESULT handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  void run(Settings initial);
  void onFrame(const TouchpadInfo& pad, const TouchFrame& frame);
  void apply(const EngineResult& result, const TouchpadInfo& pad);
  void onEvent(const GestureEvent& event, const TouchpadInfo& pad);
  void announcePad();
  void postLive(const TouchpadInfo& pad, const TouchFrame& frame, const GestureEngine& engine);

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
  std::map<HANDLE, GestureEngine> engines_;
  HANDLE guardOwner_ = nullptr;  // touchpad whose gesture is holding the cursor
  struct Gesture {
    uint64_t id = 0;
    Action action = Action::None;
    Edge edge = Edge::Left;
    double travelMm = 0;      // continuous actions: total travel
    double stepTravelMm = 0;  // stepped actions: travel not yet spent on a step
    int net = 0;
  } gesture_;
  uint64_t nextGesture_ = 1;
  ULONGLONG lastLivePost_ = 0;
  bool lastLiveEmpty_ = true;
  GestureEngine::State lastLiveState_ = GestureEngine::State::Idle;
};

}  // namespace touchi
