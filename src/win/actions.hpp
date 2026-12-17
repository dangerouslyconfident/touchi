#pragma once

#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "core/settings.hpp"

namespace touchi {

// Carries out gesture actions on a thread of its own, because brightness calls
// can take tens of milliseconds and the input thread must never wait. Level
// updates are coalesced: if the worker falls behind it jumps straight to the
// latest target. Reports what it did to `ui` as WM_TOUCHI_OSD.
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

  // Stepped actions: `steps` to perform now (negative = backward), `net` so far in the gesture.
  void step(Action action, Edge edge, int steps, int net, const std::string& keyForward,
            const std::string& keyBackward);

 private:
  struct Command {
    enum class Kind { Begin, Update, End, Step, Quit };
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

  HWND ui_;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<Command> queue_;
};

}  // namespace touchi
