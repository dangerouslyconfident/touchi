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
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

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
          [this](const TouchpadInfo& pad, const TouchFrame& frame) { onFrame(pad, frame); });
      if (input == TouchpadReader::Input::KeyPress) {
        lastTypingMs_ = nowMs();
        for (auto& [device, engine] : engines_) engine.noteTyping(lastTypingMs_);
      }
      break;  // DefWindowProc must still see WM_INPUT to clean up
    }

    case WM_INPUT_DEVICE_CHANGE: {
      HANDLE device = reinterpret_cast<HANDLE>(lParam);
      if (wParam == GIDC_REMOVAL) {
        auto it = engines_.find(device);
        if (it != engines_.end()) {
          TouchpadInfo pad;
          if (const TouchpadInfo* known = reader_.info(device)) pad = *known;
          pad.handle = device;
          apply(it->second.reset(), pad);
          engines_.erase(it);
        }
        reader_.forget(device);
      }
      announcePad();
      return 0;
    }

    case WM_TOUCHI_SETTINGS: {
      std::unique_ptr<Settings> s(reinterpret_cast<Settings*>(lParam));
      settings_ = *s;
      for (auto& [device, engine] : engines_) engine.setSettings(settings_);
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

void InputService::onFrame(const TouchpadInfo& pad, const TouchFrame& frame) {
  auto [it, inserted] = engines_.try_emplace(pad.handle);
  GestureEngine& engine = it->second;
  if (inserted) {
    engine.setSettings(settings_);
    engine.noteTyping(lastTypingMs_);
  }
  apply(engine.update(frame.contacts, frame.button, pad.size, nowMs()), pad);
  if (live_) postLive(pad, frame, engine);
}

void InputService::apply(const EngineResult& result, const TouchpadInfo& pad) {
  // With two touchpads, only the one holding the cursor may let it go.
  if (guardOwner_ == nullptr || guardOwner_ == pad.handle) {
    guard_.update(result.suppressPointer, result.releasePointer);
    guardOwner_ = result.suppressPointer ? pad.handle : nullptr;
  }
  for (const GestureEvent& e : result.events) onEvent(e, pad);
}

void InputService::onEvent(const GestureEvent& event, const TouchpadInfo& pad) {
  ActionCommand c;
  if (!actions_.onEvent(event, settings_, pad.size, c)) return;
  switch (c.kind) {
    case ActionCommand::Kind::BeginLevel: {
      POINT cursor{};
      GetCursorPos(&cursor);  // picks which display's brightness to change
      worker_.beginLevel(c.gesture, c.action, c.edge, cursor);
      break;
    }
    case ActionCommand::Kind::Level:
      worker_.updateLevel(c.gesture, c.change);
      break;
    case ActionCommand::Kind::EndLevel:
      worker_.endLevel(c.gesture);
      break;
    case ActionCommand::Kind::CancelLevel:
      worker_.cancelLevel(c.gesture);
      break;
    case ActionCommand::Kind::Step: {
      const EdgeSettings& edge = settings_.edge(c.edge);
      worker_.step(c.action, c.edge, c.steps, c.net, edge.keyForward, edge.keyBackward);
      break;
    }
  }
}

void InputService::announcePad() {
  auto info = std::make_unique<PadInfo>();
  for (HANDLE device : TouchpadReader::findTouchpads()) {
    if (const TouchpadInfo* pad = reader_.info(device)) {
      info->present = true;
      info->name = pad->name;
      info->size = pad->size;
      info->sizeMeasured = pad->sizeMeasured;
      break;
    }
  }
  if (PostMessageW(ui_, WM_TOUCHI_PADINFO, 0, reinterpret_cast<LPARAM>(info.get()))) info.release();
}

void InputService::postLive(const TouchpadInfo& pad, const TouchFrame& frame,
                            const GestureEngine& engine) {
  const ULONGLONG now = GetTickCount64();
  const bool empty = frame.contacts.empty();
  const bool changed = engine.state() != lastLiveState_ || empty != lastLiveEmpty_;
  if (!changed && now - lastLivePost_ < 15) return;  // about 60 updates a second is plenty
  lastLivePost_ = now;
  lastLiveEmpty_ = empty;
  lastLiveState_ = engine.state();

  auto live = std::make_unique<LiveFrame>();
  live->size = pad.size;
  live->contacts = frame.contacts;
  for (Contact& c : live->contacts) c.palm = engine.isPalm(c);  // including palms seen earlier
  live->candidate = engine.state() == GestureEngine::State::Candidate;
  live->active = engine.state() == GestureEngine::State::Active;
  live->edge = engine.activeEdge();
  if (PostMessageW(ui_, WM_TOUCHI_LIVE, 0, reinterpret_cast<LPARAM>(live.get()))) live.release();
}

}  // namespace touchi
