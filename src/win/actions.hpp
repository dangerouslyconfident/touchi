#pragma once

#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "core/gesture_actions.hpp"
#include "core/settings.hpp"
#include "win/app_messages.hpp"

namespace touchi {

// Carries out gesture actions on a thread of its own, because brightness calls
// can take tens of milliseconds and the input thread must never wait.
//
// Level updates and scrolling are coalesced: if the worker falls behind it
// jumps straight to the latest target. Reports what it did for the popup: it
// posts WM_TOUCHI_OSD to `ui` and the UI thread picks up the latest report
// with takeOsd(). Reports that pile up while the UI is busy are merged, never
// queued.
class ActionWorker {
 public:
  explicit ActionWorker(HWND ui);
  ~ActionWorker();
  void start();
  void stop();

  // A command from the gesture. `edge` is the settings of the edge in use
  // (custom keys, which way is forward); `cursor` picks the display whose
  // brightness changes.
  void perform(const ActionCommand& command, const EdgeSettings& edge, POINT cursor);
  // A finger just landed on an edge that changes this level: open the volume
  // or brightness control now, while the gesture is still being recognised,
  // so the swipe responds from its first millimetre.
  void prepare(Action action, POINT cursor);
  // A finger landed somewhere on the pad: stops a scroll that is still gliding.
  void touched();

  // UI thread, on WM_TOUCHI_OSD: the newest report, if there's one not yet taken.
  bool takeOsd(OsdInfo& out);

 private:
  struct Job {
    enum class Kind { Command, Prepare, Touch, Quit };
    Kind kind = Kind::Quit;
    ActionCommand command;
    POINT cursor{};
    std::string keyForward, keyBackward;
  };

  void push(Job job);
  void run();
  void report(const OsdInfo& info);

  HWND ui_;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<Job> queue_;

  std::mutex osdMutex_;
  OsdInfo osd_;
  bool osdPosted_ = false;  // a WM_TOUCHI_OSD is on its way and hasn't been taken
};

}  // namespace touchi
