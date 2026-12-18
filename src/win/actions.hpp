#pragma once

#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "core/settings.hpp"
#include "win/app_messages.hpp"

namespace touchi {

// Carries out gesture actions on a thread of its own, because brightness calls
// can take tens of milliseconds and the input thread must never wait. Level
// updates are coalesced: if the worker falls behind it jumps straight to the
// latest target. Reports what it did for the popup: it posts WM_TOUCHI_OSD to
// `ui` and the UI thread picks up the latest report with takeOsd(). Reports that
// pile up while the UI is busy are merged, never queued.
class ActionWorker {
 public:
  explicit ActionWorker(HWND ui);
  ~ActionWorker();
  void start();
  void stop();

  // Volume / brightness. `change` is the total change since beginLevel, in 0..1 units.
  void beginLevel(uint64_t gesture, Action action, Edge edge, POINT cursor);
  void updateLevel(uint64_t gesture, double change);
  void endLevel(uint64_t gesture);
  // The gesture was a palm: put the level back where it started.
  void cancelLevel(uint64_t gesture);

  // Stepped actions: `steps` to perform now (negative = backward), `net` so far in the gesture.
  void step(Action action, Edge edge, int steps, int net, const std::string& keyForward,
            const std::string& keyBackward);

  // UI thread, on WM_TOUCHI_OSD: the newest report, if there's one not yet taken.
  bool takeOsd(OsdInfo& out);

 private:
  struct Command {
    enum class Kind { Begin, Update, End, Cancel, Step, Quit };
    Kind kind = Kind::Quit;
    uint64_t gesture = 0;
    Action action = Action::None;
    Edge edge = Edge::Bottom;
    POINT cursor{};
    double change = 0;
    int steps = 0;
    int net = 0;
    std::string keyForward, keyBackward;
  };

  void push(Command c);
  void run();
  void report(const OsdInfo& info);

  HWND ui_;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<Command> queue_;

  std::mutex osdMutex_;
  OsdInfo osd_;
  bool osdPosted_ = false;  // a WM_TOUCHI_OSD is on its way and hasn't been taken
};

}  // namespace touchi
