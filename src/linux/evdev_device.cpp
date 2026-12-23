#include "linux/evdev_device.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>

#include "linux/virtual_keyboard.hpp"

namespace touchi::evdev {
namespace {

constexpr size_t kLongBits = sizeof(unsigned long) * 8;

// A bitmask from one of the EVIOCGBIT-style ioctls.
class Bits {
 public:
  explicit Bits(size_t count) : words_((count + kLongBits - 1) / kLongBits, 0) {}
  unsigned long* data() { return words_.data(); }
  size_t bytes() const { return words_.size() * sizeof(unsigned long); }
  bool has(size_t bit) const {
    return bit / kLongBits < words_.size() && (words_[bit / kLongBits] >> (bit % kLongBits)) & 1UL;
  }

 private:
  std::vector<unsigned long> words_;
};

Bits eventBits(int fd, int type, size_t count) {
  Bits bits(count);
  if (ioctl(fd, EVIOCGBIT(type, bits.bytes()), bits.data()) < 0) return Bits(count);
  return bits;
}

std::string deviceName(int fd) {
  char name[256] = {};
  if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) < 0) return {};
  return name;
}

// Touchpads report several fingers with positions and a finger tool, and
// aren't screens (INPUT_PROP_DIRECT) or tablets with a pen.
bool looksLikeTouchpad(int fd) {
  const Bits types = eventBits(fd, 0, EV_MAX + 1);
  if (!types.has(EV_ABS) || !types.has(EV_KEY)) return false;
  const Bits abs = eventBits(fd, EV_ABS, ABS_MAX + 1);
  const Bits keys = eventBits(fd, EV_KEY, KEY_MAX + 1);
  Bits props(INPUT_PROP_CNT);
  ioctl(fd, EVIOCGPROP(props.bytes()), props.data());
  return abs.has(ABS_MT_SLOT) && abs.has(ABS_MT_POSITION_X) && abs.has(ABS_MT_POSITION_Y) &&
         keys.has(BTN_TOOL_FINGER) && !keys.has(BTN_TOOL_PEN) && !props.has(INPUT_PROP_DIRECT);
}

// Something you type on: it has letters and a space bar. touchi's own virtual
// keyboard doesn't count, or its key presses would look like typing.
bool looksLikeKeyboard(int fd, const std::string& name) {
  const Bits types = eventBits(fd, 0, EV_MAX + 1);
  if (!types.has(EV_KEY) || name == VirtualKeyboard::kName) return false;
  const Bits keys = eventBits(fd, EV_KEY, KEY_MAX + 1);
  return keys.has(KEY_A) && keys.has(KEY_Z) && keys.has(KEY_SPACE) && keys.has(KEY_ENTER);
}

bool isModifier(int code) {
  switch (code) {
    case KEY_LEFTCTRL: case KEY_RIGHTCTRL: case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT:
    case KEY_LEFTALT: case KEY_RIGHTALT: case KEY_LEFTMETA: case KEY_RIGHTMETA:
      return true;
    default:
      return false;
  }
}

int openNode(const std::string& path) {
  return ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

}  // namespace

std::vector<std::string> eventNodes() {
  std::vector<std::string> nodes;
  if (DIR* dir = opendir("/dev/input")) {
    while (const dirent* entry = readdir(dir))
      if (std::strncmp(entry->d_name, "event", 5) == 0)
        nodes.push_back(std::string("/dev/input/") + entry->d_name);
    closedir(dir);
  }
  // event2 before event10.
  std::sort(nodes.begin(), nodes.end(), [](const std::string& a, const std::string& b) {
    return a.size() != b.size() ? a.size() < b.size() : a < b;
  });
  return nodes;
}

Probe probe(const std::string& path) {
  Probe p;
  const int fd = openNode(path);
  if (fd < 0) {
    p.kind = Kind::Unreadable;
    p.error = errno;
    return p;
  }
  p.name = deviceName(fd);
  if (looksLikeTouchpad(fd)) p.kind = Kind::Touchpad;
  else if (looksLikeKeyboard(fd, p.name)) p.kind = Kind::Keyboard;
  close(fd);
  return p;
}

// ------------------------------------------------------------------ Touchpad

std::unique_ptr<Touchpad> Touchpad::open(const std::string& path, std::string& error) {
  const int fd = openNode(path);
  if (fd < 0) {
    error = std::strerror(errno);
    return nullptr;
  }
  if (!looksLikeTouchpad(fd)) {
    error = "not a touchpad";
    close(fd);
    return nullptr;
  }
  input_absinfo x{}, y{}, slot{};
  if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &x) < 0 ||
      ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &y) < 0 ||
      ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) < 0 || x.maximum <= x.minimum ||
      y.maximum <= y.minimum) {
    error = "its size can't be read";
    close(fd);
    return nullptr;
  }
  std::unique_ptr<Touchpad> pad(new Touchpad);
  pad->fd_ = fd;
  pad->path_ = path;
  pad->name_ = deviceName(fd);
  pad->slots_ = std::max(1, slot.maximum + 1);
  const Bits abs = eventBits(fd, EV_ABS, ABS_MAX + 1);
  pad->hasToolType_ = abs.has(ABS_MT_TOOL_TYPE);
  input_absinfo major{};
  pad->hasTouchMajor_ = abs.has(ABS_MT_TOUCH_MAJOR) &&
                        ioctl(fd, EVIOCGABS(ABS_MT_TOUCH_MAJOR), &major) >= 0 && major.maximum > major.minimum;
  pad->parser_.configure({x.minimum, x.maximum, x.resolution}, {y.minimum, y.maximum, y.resolution},
                         pad->slots_, slot.value,
                         pad->hasTouchMajor_ ? evdev::Axis{major.minimum, major.maximum, major.resolution}
                                             : evdev::Axis{});
  pad->resync();  // fingers may already be down
  return pad;
}

Touchpad::~Touchpad() {
  if (fd_ >= 0) close(fd_);
}

void Touchpad::resync() {
  // EVIOCGMTSLOTS fills one value per slot after the code it was asked for.
  std::vector<int32_t> ids(1 + slots_), xs(1 + slots_), ys(1 + slots_), tools(1 + slots_, 0),
      majors(1 + slots_, 0);
  auto query = [this](std::vector<int32_t>& v, uint32_t code) {
    v[0] = static_cast<int32_t>(code);
    return ioctl(fd_, EVIOCGMTSLOTS(v.size() * sizeof(int32_t)), v.data()) >= 0;
  };
  if (!query(ids, ABS_MT_TRACKING_ID) || !query(xs, ABS_MT_POSITION_X) ||
      !query(ys, ABS_MT_POSITION_Y))
    return;
  if (hasToolType_ && !query(tools, ABS_MT_TOOL_TYPE)) std::fill(tools.begin(), tools.end(), 0);
  if (hasTouchMajor_ && !query(majors, ABS_MT_TOUCH_MAJOR)) std::fill(majors.begin(), majors.end(), 0);
  for (int i = 0; i < slots_; ++i)
    parser_.setSlot(i, ids[1 + i], xs[1 + i], ys[1 + i], tools[1 + i] == kMtToolPalm, majors[1 + i]);

  input_absinfo slot{};
  if (ioctl(fd_, EVIOCGABS(ABS_MT_SLOT), &slot) >= 0) parser_.setCurrentSlot(slot.value);
  Bits keys(KEY_MAX + 1);
  if (ioctl(fd_, EVIOCGKEY(keys.bytes()), keys.data()) >= 0)
    parser_.setButton(keys.has(BTN_LEFT) || keys.has(BTN_RIGHT) || keys.has(BTN_MIDDLE));
  parser_.rebuild();
}

bool Touchpad::read(const FrameHandler& onFrame) {
  input_event events[64];
  for (;;) {
    const ssize_t n = ::read(fd_, events, sizeof events);
    if (n < 0) {
      if (errno == EINTR) continue;
      return errno == EAGAIN;  // EAGAIN: all read. ENODEV: unplugged.
    }
    if (n == 0) return false;
    const size_t count = static_cast<size_t>(n) / sizeof(input_event);
    for (size_t i = 0; i < count; ++i) {
      if (!parser_.feed(events[i].type, events[i].code, events[i].value)) continue;
      if (parser_.needsResync()) resync();
      onFrame(parser_.contacts(), parser_.button());
    }
    if (count < std::size(events)) return true;
  }
}

// ------------------------------------------------------------------ Keyboard

std::unique_ptr<Keyboard> Keyboard::open(const std::string& path, std::string& error) {
  const int fd = openNode(path);
  if (fd < 0) {
    error = std::strerror(errno);
    return nullptr;
  }
  if (!looksLikeKeyboard(fd, deviceName(fd))) {
    error = "not a keyboard";
    close(fd);
    return nullptr;
  }
  std::unique_ptr<Keyboard> keyboard(new Keyboard);
  keyboard->fd_ = fd;
  keyboard->path_ = path;
  return keyboard;
}

Keyboard::~Keyboard() {
  if (fd_ >= 0) close(fd_);
}

bool Keyboard::read(bool& typed) {
  input_event events[64];
  for (;;) {
    const ssize_t n = ::read(fd_, events, sizeof events);
    if (n < 0) {
      if (errno == EINTR) continue;
      return errno == EAGAIN;
    }
    if (n == 0) return false;
    const size_t count = static_cast<size_t>(n) / sizeof(input_event);
    for (size_t i = 0; i < count; ++i)
      if (events[i].type == EV_KEY && events[i].value != 0 && events[i].code < BTN_MISC &&
          !isModifier(events[i].code))
        typed = true;
    if (count < std::size(events)) return true;
  }
}

}  // namespace touchi::evdev
