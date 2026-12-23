// A fake touchpad and keyboard for testing touchi on Linux without hardware.
// They're created through uinput, so touchi reads them exactly like real ones.
//
//   fake_input play          every scenario below, with pauses between them
//   fake_input swipe         one swipe up the right edge (40 mm in 0.4 s)
//   fake_input slowswipe     the same swipe, taking 2 s
//   fake_input latepalm      a swipe whose finger turns out to be a palm
//   fake_input listen SECS [mouse]
//                            print the keys touchi's virtual keyboard presses and,
//                            with "mouse", the wheel turns of its virtual mouse
//
// Needs write access to /dev/uinput (CI runs it with sudo). See e2e.sh.
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

// 100 x 66.7 mm at 12 units per mm.
constexpr int kMaxX = 1200, kMaxY = 800, kRes = 12;
constexpr int kRightEdgeX = 1160;  // 96.7 mm: inside the right edge's 8 mm zone

void sleepMs(int ms) {
  timespec ts{ms / 1000, (ms % 1000) * 1000000L};
  nanosleep(&ts, nullptr);
}

void fail(const char* what) {
  std::fprintf(stderr, "fake_input: %s: %s\n", what, std::strerror(errno));
  std::exit(1);
}

class Device {
 public:
  ~Device() {
    if (fd_ >= 0) {
      ioctl(fd_, UI_DEV_DESTROY);
      close(fd_);
    }
  }
  void ev(int type, int code, int value) {
    input_event e{};
    e.type = static_cast<__u16>(type);
    e.code = static_cast<__u16>(code);
    e.value = value;
    if (write(fd_, &e, sizeof e) != static_cast<ssize_t>(sizeof e)) fail("write");
  }
  void syn() { ev(EV_SYN, SYN_REPORT, 0); }

 protected:
  void begin() {
    fd_ = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd_ < 0) fail("open /dev/uinput");
  }
  void create(const char* name) {
    uinput_setup setup{};
    setup.id.bustype = BUS_VIRTUAL;
    setup.id.vendor = 0x1234;
    setup.id.product = 0x5678;
    std::strncpy(setup.name, name, UINPUT_MAX_NAME_SIZE - 1);
    if (ioctl(fd_, UI_DEV_SETUP, &setup) < 0 || ioctl(fd_, UI_DEV_CREATE) < 0) fail("create");
  }
  void absAxis(int code, int min, int max, int resolution = 0) {
    uinput_abs_setup a{};
    a.code = static_cast<__u16>(code);
    a.absinfo.minimum = min;
    a.absinfo.maximum = max;
    a.absinfo.resolution = resolution;
    if (ioctl(fd_, UI_SET_ABSBIT, code) < 0 || ioctl(fd_, UI_ABS_SETUP, &a) < 0) fail("abs");
  }
  int fd_ = -1;
};

class Touchpad : public Device {
 public:
  Touchpad() {
    begin();
    ioctl(fd_, UI_SET_EVBIT, EV_KEY);
    ioctl(fd_, UI_SET_EVBIT, EV_ABS);
    ioctl(fd_, UI_SET_EVBIT, EV_SYN);
    for (int key : {BTN_LEFT, BTN_TOUCH, BTN_TOOL_FINGER, BTN_TOOL_DOUBLETAP, BTN_TOOL_TRIPLETAP})
      ioctl(fd_, UI_SET_KEYBIT, key);
    ioctl(fd_, UI_SET_PROPBIT, INPUT_PROP_POINTER);
    ioctl(fd_, UI_SET_PROPBIT, INPUT_PROP_BUTTONPAD);
    absAxis(ABS_X, 0, kMaxX, kRes);
    absAxis(ABS_Y, 0, kMaxY, kRes);
    absAxis(ABS_MT_SLOT, 0, 4);
    absAxis(ABS_MT_POSITION_X, 0, kMaxX, kRes);
    absAxis(ABS_MT_POSITION_Y, 0, kMaxY, kRes);
    absAxis(ABS_MT_TRACKING_ID, 0, 65535);
    absAxis(ABS_MT_TOOL_TYPE, 0, MT_TOOL_MAX);
    create("fake touchpad");
  }
  void land(int x, int y, int tool = MT_TOOL_FINGER) {
    ev(EV_ABS, ABS_MT_SLOT, 0);
    ev(EV_ABS, ABS_MT_TRACKING_ID, ++id_);
    ev(EV_ABS, ABS_MT_TOOL_TYPE, tool);
    at(x, y);
    ev(EV_KEY, BTN_TOUCH, 1);
    ev(EV_KEY, BTN_TOOL_FINGER, 1);
    syn();
  }
  void move(int x, int y) {
    at(x, y);
    syn();
  }
  void becomePalm() {
    ev(EV_ABS, ABS_MT_TOOL_TYPE, MT_TOOL_PALM);
    syn();
  }
  void lift() {
    ev(EV_ABS, ABS_MT_TRACKING_ID, -1);
    ev(EV_KEY, BTN_TOUCH, 0);
    ev(EV_KEY, BTN_TOOL_FINGER, 0);
    syn();
  }
  // Slides from y0 to y1 at x over `ms`, one report every 10 ms like real hardware.
  void slide(int x, int y0, int y1, int ms) {
    const int steps = ms / 10;
    for (int i = 1; i <= steps; ++i) {
      sleepMs(10);
      move(x, y0 + (y1 - y0) * i / steps);
    }
  }

 private:
  void at(int x, int y) {
    ev(EV_ABS, ABS_MT_POSITION_X, x);
    ev(EV_ABS, ABS_MT_POSITION_Y, y);
    ev(EV_ABS, ABS_X, x);
    ev(EV_ABS, ABS_Y, y);
  }
  int id_ = 100;
};

class Keyboard : public Device {
 public:
  Keyboard() {
    begin();
    ioctl(fd_, UI_SET_EVBIT, EV_KEY);
    ioctl(fd_, UI_SET_EVBIT, EV_SYN);
    for (int key = KEY_ESC; key <= KEY_KPDOT; ++key) ioctl(fd_, UI_SET_KEYBIT, key);
    create("fake keyboard");
  }
  void type(int key) {
    ev(EV_KEY, key, 1);
    syn();
    ev(EV_KEY, key, 0);
    syn();
  }
};

void say(const char* step) {
  std::printf("== %s\n", step);
  std::fflush(stdout);
}

// A finger lands on the right edge and slides up 40 mm.
void swipe(Touchpad& pad) {
  pad.land(kRightEdgeX, 640);
  pad.slide(kRightEdgeX, 640, 160, 400);
  pad.lift();
}

// The same 40 mm, slowly: 2 seconds.
void slowSwipe(Touchpad& pad) {
  pad.land(kRightEdgeX, 640);
  pad.slide(kRightEdgeX, 640, 160, 2000);
  pad.lift();
}

// Slides 20 mm as a finger, then the touchpad decides it's a palm.
void latePalm(Touchpad& pad) {
  pad.land(kRightEdgeX, 640);
  pad.slide(kRightEdgeX, 640, 400, 300);
  pad.becomePalm();
  pad.slide(kRightEdgeX, 400, 280, 150);
  pad.lift();
}

int play() {
  Touchpad pad;
  Keyboard keyboard;
  sleepMs(1500);  // time for touchi to notice the new devices

  say("swipe");  // a gesture
  swipe(pad);
  sleepMs(700);

  say("palm");  // flagged as a palm from the start: nothing
  pad.land(kRightEdgeX, 640, MT_TOOL_PALM);
  pad.slide(kRightEdgeX, 640, 160, 400);
  pad.lift();
  sleepMs(700);

  say("late palm");  // a gesture that is cancelled
  latePalm(pad);
  sleepMs(700);

  say("typing");  // a swipe right after a key press: ignored
  keyboard.type(KEY_A);
  sleepMs(150);
  swipe(pad);
  sleepMs(900);

  say("after typing");  // long enough after: a gesture
  swipe(pad);
  sleepMs(500);
  return 0;
}

int one(void (*scenario)(Touchpad&)) {
  Touchpad pad;
  sleepMs(1500);
  scenario(pad);
  sleepMs(300);
  return 0;
}

// Opens the input device called `wanted`, waiting up to 5 s for it to appear.
int openNamed(const char* wanted) {
  for (int attempt = 0; attempt < 50; ++attempt) {
    for (int i = 0; i < 64; ++i) {
      const std::string path = "/dev/input/event" + std::to_string(i);
      const int f = open(path.c_str(), O_RDONLY | O_NONBLOCK);
      if (f < 0) continue;
      char name[256] = {};
      ioctl(f, EVIOCGNAME(sizeof name - 1), name);
      if (std::strcmp(name, wanted) == 0) return f;
      close(f);
    }
    sleepMs(100);
  }
  std::fprintf(stderr, "fake_input: %s isn't there\n", wanted);
  return -1;
}

// Prints the keys pressed on touchi's virtual keyboard, and the wheel turns of
// its virtual mouse.
int listen(int seconds, bool withMouse) {
  const int fd = openNamed("touchi virtual keyboard");
  const int mouse = withMouse ? openNamed("touchi virtual mouse") : -1;
  if (fd < 0 || (withMouse && mouse < 0)) return 1;
  std::printf("listening\n");
  std::fflush(stdout);
  timespec start{};
  clock_gettime(CLOCK_MONOTONIC, &start);
  for (;;) {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    const long left = seconds * 1000L - ((now.tv_sec - start.tv_sec) * 1000L +
                                         (now.tv_nsec - start.tv_nsec) / 1000000L);
    if (left <= 0) break;
    pollfd p[2] = {{fd, POLLIN, 0}, {mouse, POLLIN, 0}};
    if (poll(p, mouse >= 0 ? 2 : 1, static_cast<int>(left)) <= 0) continue;
    input_event e{};
    while (read(fd, &e, sizeof e) == static_cast<ssize_t>(sizeof e))
      if (e.type == EV_KEY) std::printf("key %d %d\n", e.code, e.value);
    while (mouse >= 0 && read(mouse, &e, sizeof e) == static_cast<ssize_t>(sizeof e))
      if (e.type == EV_REL) std::printf("rel %d %d\n", e.code, e.value);
    std::fflush(stdout);
  }
  close(fd);
  if (mouse >= 0) close(mouse);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string command = argc > 1 ? argv[1] : "";
  if (command == "play") return play();
  if (command == "swipe") return one(swipe);
  if (command == "slowswipe") return one(slowSwipe);
  if (command == "latepalm") return one(latePalm);
  if (command == "listen" && argc > 2)
    return listen(std::atoi(argv[2]), argc > 3 && std::strcmp(argv[3], "mouse") == 0);
  std::fprintf(stderr, "usage: fake_input play | swipe | slowswipe | latepalm | listen SECONDS [mouse]\n");
  return 2;
}
