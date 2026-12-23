#include "win/input_service.hpp"

#include <memory>

#include "win/actions.hpp"
#include "win/app_messages.hpp"

namespace touchi {
namespace {

// A steady millisecond clock with sub-millisecond resolution (GetTickCount64
// only moves every 15.6 ms, too coarse for the gesture engine's timings).
double nowMs() {
  static const double msPerTick = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 1000.0 / static_cast<double>(f.QuadPart);
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return static_cast<double>(t.QuadPart) * msPerTick;
}

// A glide lasts at most this long (see ScrollCoaster).
constexpr double kGlideCatchMs = 3000;

}  // namespace

InputService::InputService(HWND ui, ActionWorker& worker) : ui_(ui), worker_(worker) {}

InputService::~InputService() { stop(); }

bool InputService::start(const Settings& settings) {
  if (thread_.joinable()) return true;
  thread_ = std::thread([this, settings] { run(settings); });
  std::unique_lock lock(startMutex_);
  startCv_.wait(lock, [this] { return startDone_; });
  if (!startOk_) {
    lock.unlock();
    thread_.join();
  }
  return startOk_;
}

void InputService::stop() {
  if (!thread_.joinable()) return;
  if (HWND hwnd = hwnd_.load()) PostMessageW(hwnd, WM_CLOSE, 0, 0);
  thread_.join();
  hwnd_ = nullptr;
}

void InputService::applySettings(const Settings& settings) {
  HWND hwnd = hwnd_.load();
  auto* copy = new Settings(settings);
  if (!hwnd || !PostMessageW(hwnd, WM_TOUCHI_SETTINGS, 0, reinterpret_cast<LPARAM>(copy)))
    delete copy;
}

void InputService::run(Settings initial) {
  settings_ = initial;
  // Windows waits on this thread for every mouse move while the hook is in;
  // the higher priority keeps that wait short even when the machine is busy.
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

  HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = wndProc;
  wc.hInstance = instance;
  wc.lpszClassName = L"TouchiInput";
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0,
                              nullptr, nullptr, instance, this);
  const bool ok = hwnd && TouchpadReader::registerWindow(hwnd) && guard_.selfTest();
  hwnd_ = hwnd;
  {
    std::lock_guard lock(startMutex_);
    startDone_ = true;
    startOk_ = ok;
  }
  startCv_.notify_all();
  if (!ok) {
    if (hwnd) DestroyWindow(hwnd);
    return;
  }

  watchKeyboard();
  announcePad();
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  guard_.update(false, true);
}

// Key presses are only needed for the typing guard: listen only while it's on.
void InputService::watchKeyboard() {
  const bool want = settings_.enabled && settings_.typingGuardSeconds > 0;
  HWND hwnd = hwnd_.load();
  if (want == watchingKeyboard_ || !hwnd) return;
  if (TouchpadReader::watchKeyboard(hwnd, want) || !want) watchingKeyboard_ = want;
}

LRESULT CALLBACK InputService::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<InputService*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->handle(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT InputService::handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_INPUT: {
      const auto input = reader_.onRawInput(
          reinterpret_cast<HRAWINPUT>(lParam),
          [this](const TouchpadInfo& info, const TouchFrame& frame) { onFrame(info, frame); });
      if (input == TouchpadReader::Input::KeyPress) {
        lastTypingMs_ = nowMs();
        for (auto& [device, pad] : pads_) pad.engine.noteTyping(lastTypingMs_);
      }
      break;  // DefWindowProc must still see WM_INPUT to clean up
    }

    case WM_INPUT_DEVICE_CHANGE: {
      HANDLE device = reinterpret_cast<HANDLE>(lParam);
      if (wParam == GIDC_REMOVAL) {
        auto it = pads_.find(device);
        if (it != pads_.end()) {
          TouchpadInfo info;
          if (const TouchpadInfo* known = reader_.info(device)) info = *known;
          info.handle = device;
          apply(it->second.engine.reset(), info, it->second);
          pads_.erase(it);
        }
        reader_.forget(device);
      }
      announcePad();
      return 0;
    }

    case WM_TOUCHI_SETTINGS: {
      std::unique_ptr<Settings> s(reinterpret_cast<Settings*>(lParam));
      settings_ = std::move(*s);
      // Profiles may have moved in memory: point every touchpad at the new copy.
      const EdgeSet& edges = settings_.edgesFor(settings_.apps.empty() ? "" : foreground_.exe());
      for (auto& [device, pad] : pads_) {
        pad.engine.setSettings(settings_);
        pad.engine.setEdges(edges);
        pad.edges = &edges;
      }
      watchKeyboard();
      return 0;
    }

    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;

    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Before a touch that may start a gesture: use the edges of the app in front.
void InputService::pickEdges(Pad& pad) {
  const EdgeSet* want =
      settings_.apps.empty() ? &settings_.edges : &settings_.edgesFor(foreground_.exe());
  if (want == pad.edges) return;
  pad.engine.setEdges(*want);
  pad.edges = want;
}

// Volume and brightness take a moment to open (brightness up to tens of
// milliseconds): start on it while the engine is still deciding.
void InputService::prepare(const Pad& pad) {
  for (Edge e : kAllEdges) {
    const Action action = (*pad.edges)[static_cast<int>(e)].action;
    if (pad.engine.candidateFor(e) && isContinuous(action)) {
      POINT cursor{};
      GetCursorPos(&cursor);
      worker_.prepare(action, cursor);
      return;  // one level at a time: corners rarely have two
    }
  }
}

void InputService::onFrame(const TouchpadInfo& info, const TouchFrame& frame) {
  auto [it, inserted] = pads_.try_emplace(info.handle);
  Pad& pad = it->second;
  if (inserted) {
    pad.engine.setSettings(settings_);
    pad.edges = &settings_.edges;
    pad.engine.noteTyping(lastTypingMs_);
  }
  const double now = nowMs();
  const bool down = !frame.contacts.empty();
  // A new touch catches a scroll that is still gliding, as on a phone.
  if (down && !pad.down && now - lastScrollMs_ < kGlideCatchMs) worker_.touched();
  pad.down = down;
  if (pad.engine.state() == GestureEngine::State::Idle && down) pickEdges(pad);
  const EngineResult result = pad.engine.update(frame.contacts, frame.button, info.size, now);
  if (result.candidateStarted) prepare(pad);
  apply(result, info, pad);
  if (live_) postLive(info, frame, pad.engine);
}

void InputService::apply(const EngineResult& result, const TouchpadInfo& info, Pad& pad) {
  // With two touchpads, only the one holding the cursor may let it go.
  if (guardOwner_ == nullptr || guardOwner_ == info.handle) {
    guard_.update(result.suppressPointer, result.releasePointer);
    guardOwner_ = result.suppressPointer ? info.handle : nullptr;
  }
  for (const GestureEvent& e : result.events) onEvent(e, info, pad);
}

void InputService::onEvent(const GestureEvent& event, const TouchpadInfo& info, Pad& pad) {
  const EdgeSet& edges = pad.edges ? *pad.edges : settings_.edges;
  ActionCommand c;
  if (!actions_.onEvent(event, edges, info.size, c)) return;
  if (c.kind == ActionCommand::Kind::Finish && c.action == Action::Scroll) lastScrollMs_ = nowMs();
  POINT cursor{};
  if (c.kind == ActionCommand::Kind::BeginLevel) GetCursorPos(&cursor);  // picks the display
  worker_.perform(c, edges[static_cast<int>(c.edge)], cursor);
}

void InputService::announcePad() {
  auto info = std::make_unique<PadInfo>();
  for (HANDLE device : TouchpadReader::findTouchpads()) {
    if (const TouchpadInfo* pad = reader_.info(device)) {
      info->present = true;
      info->name = pad->name;
      info->size = pad->size;
      info->sizeMeasured = pad->sizeMeasured;
      info->reportsSize = pad->hasContactSize;
      break;
    }
  }
  if (PostMessageW(ui_, WM_TOUCHI_PADINFO, 0, reinterpret_cast<LPARAM>(info.get()))) info.release();
}

void InputService::postLive(const TouchpadInfo& info, const TouchFrame& frame,
                            const GestureEngine& engine) {
  const ULONGLONG now = GetTickCount64();
  const bool empty = frame.contacts.empty();
  const bool changed = engine.state() != lastLiveState_ || empty != lastLiveEmpty_;
  if (!changed && now - lastLivePost_ < 15) return;  // about 60 updates a second is plenty
  lastLivePost_ = now;
  lastLiveEmpty_ = empty;
  lastLiveState_ = engine.state();

  auto live = std::make_unique<LiveFrame>();
  live->size = info.size;
  live->contacts = frame.contacts;
  live->resting.reserve(live->contacts.size());
  for (Contact& c : live->contacts) {
    c.palm = engine.isPalm(c);  // including palms seen earlier
    live->resting.push_back(engine.isResting(c));
  }
  live->candidate = engine.state() == GestureEngine::State::Candidate;
  live->active = engine.state() == GestureEngine::State::Active;
  live->edge = engine.activeEdge();
  if (PostMessageW(ui_, WM_TOUCHI_LIVE, 0, reinterpret_cast<LPARAM>(live.get()))) live.release();
}

}  // namespace touchi
