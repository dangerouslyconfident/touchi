#pragma once

// Linux input devices (/dev/input/event*): finding touchpads and keyboards and
// reading them. Uses the kernel's evdev interface directly, so there's nothing
// to install besides touchi itself.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/gesture.hpp"
#include "core/mt_parser.hpp"

namespace touchi::evdev {

enum class Kind { Unreadable, Touchpad, Keyboard, Other };

struct Probe {
  Kind kind = Kind::Other;
  std::string name;
  int error = 0;  // errno when Unreadable
};

// The event nodes in /dev/input, in order.
std::vector<std::string> eventNodes();
// What the device at `path` is. Needs read access to it.
Probe probe(const std::string& path);

class Touchpad {
 public:
  // nullptr (with `error` set) if it can't be opened or isn't a touchpad.
  static std::unique_ptr<Touchpad> open(const std::string& path, std::string& error);
  ~Touchpad();
  Touchpad(const Touchpad&) = delete;
  Touchpad& operator=(const Touchpad&) = delete;

  int fd() const { return fd_; }
  const std::string& path() const { return path_; }
  const std::string& name() const { return name_; }
  PadSize size() const { return parser_.size(); }
  bool sizeMeasured() const { return parser_.sizeMeasured(); }
  int slots() const { return slots_; }
  bool reportsPalms() const { return hasToolType_; }
  bool reportsSize() const { return hasTouchMajor_; }  // contact sizes, which help spot palms

  using FrameHandler = std::function<void(const std::vector<Contact>& contacts, bool button)>;
  // Reads everything waiting, calling onFrame after each complete frame.
  // Returns false once the device has gone away.
  bool read(const FrameHandler& onFrame);

 private:
  Touchpad() = default;
  void resync();  // reads the device's current state, after lost events or on opening

  int fd_ = -1;
  std::string path_, name_;
  int slots_ = 0;
  bool hasToolType_ = false;
  bool hasTouchMajor_ = false;
  MtParser parser_;
};

class Keyboard {
 public:
  static std::unique_ptr<Keyboard> open(const std::string& path, std::string& error);
  ~Keyboard();
  Keyboard(const Keyboard&) = delete;
  Keyboard& operator=(const Keyboard&) = delete;

  int fd() const { return fd_; }
  const std::string& path() const { return path_; }
  // Reads everything waiting; `typed` says whether a key went down (not a
  // modifier on its own). Which key is never looked at beyond that. Returns
  // false once the device has gone away.
  bool read(bool& typed);

 private:
  Keyboard() = default;
  int fd_ = -1;
  std::string path_;
};

}  // namespace touchi::evdev
