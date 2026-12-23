// touchi: edge gestures for any Windows Precision Touchpad.
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <cwchar>
#include <filesystem>
#include <memory>
#include <string>

#include "core/settings.hpp"
#include "win/actions.hpp"
#include "win/app_messages.hpp"
#include "win/autostart.hpp"
#include "win/folder_watcher.hpp"
#include "win/gdiplus_inc.hpp"
#include "win/input_service.hpp"
#include "win/osd.hpp"
#include "win/settings_window.hpp"
#include "win/theme.hpp"
#include "win/tray.hpp"

namespace touchi {
namespace {

// The main window's class: how other copies and the installer find this one.
// TOUCHI_INSTANCE (for testing) gives a copy its own name, so a test build can
// run beside an installed one without either noticing the other.
const std::wstring& instanceSuffix() {
  static const std::wstring suffix = [] {
    wchar_t buf[64] = L"";
    const DWORD n = GetEnvironmentVariableW(L"TOUCHI_INSTANCE", buf, 64);
    return n > 0 && n < 64 ? L"." + std::wstring(buf, n) : std::wstring();
  }();
  return suffix;
}
const wchar_t* mainClass() {
  static const std::wstring name = L"TouchiMain" + instanceSuffix();
  return name.c_str();
}
constexpr UINT_PTR kSaveTimer = 1;
constexpr UINT kSaveDelayMs = 400;  // sliders fire constantly: write the file once they settle
constexpr UINT_PTR kTrimTimer = 2;
constexpr UINT kTrimDelayMs = 3000;
constexpr UINT_PTR kReloadTimer = 3;
constexpr UINT kReloadDelayMs = 250;  // editors may write a file in several goes

enum MenuCommand : UINT { kMenuSettings = 1, kMenuEnabled, kMenuQuit };

struct Options {
  bool background = false;    // started at sign-in: don't open any window
  bool showSettings = false;
  SettingsPage page = SettingsPage::Edges;
  DWORD replacePid = 0;       // a copy that is handing over to this one
  bool quit = false;          // close the running copy, then exit (used by the installer)
  int setEnabled = -1;        // --disable / --enable / --toggle: 0, 1, 2
  bool uninstall = false;     // undo what this copy set up, then exit (used by the uninstaller)
};

// Asks the running copy to quit, even one running as administrator, and waits
// for it to go. True once none is running.
bool quitRunningCopy() {
  for (int attempt = 0; attempt < 3; ++attempt) {
    HWND other = FindWindowW(mainClass(), nullptr);
    if (!other) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(other, &pid);
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(other, WM_TOUCHI_QUIT, 0, 0);
    if (process) {
      WaitForSingleObject(process, 5000);
      CloseHandle(process);
    } else {
      Sleep(1000);
    }
  }
  return FindWindowW(mainClass(), nullptr) == nullptr;
}

// Run by the uninstaller before it deletes the app: stops it and turns off
// "Start with Windows" for this copy. The admin-mode sign-in task can only be
// removed with admin rights, so Windows asks for them if that task exists.
int uninstall() {
  quitRunningCopy();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!removeAutostartOfThisCopy() && elevatedAutostartEnabled() && !isElevated())
    relaunchElevated(nullptr, L"--uninstall", true);
  CoUninitialize();
  return 0;
}

// settings.ini next to the .exe makes a portable install; otherwise %APPDATA%.
// `moved` is set when the folder from the app's old name was taken over.
std::filesystem::path settingsFilePath(bool& moved) {
  moved = false;
  wchar_t exe[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const auto portable = std::filesystem::path(std::wstring(exe, n)).parent_path() / L"settings.ini";
  std::error_code ec;
  if (std::filesystem::exists(portable, ec)) return portable;
  wchar_t appData[MAX_PATH];
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) return portable;
  const auto folder = std::filesystem::path(appData) / L"touchi";
  // The app used to be called trackpadthingy: keep its settings.
  const auto oldFolder = std::filesystem::path(appData) / L"trackpadthingy";
  if (!std::filesystem::exists(folder, ec) && std::filesystem::exists(oldFolder / L"settings.ini", ec)) {
    std::filesystem::rename(oldFolder, folder, ec);
    moved = !ec;
  }
  return folder / L"settings.ini";
}

// "touchi --disable" and friends with no copy running: change the file.
int setEnabledInFile(const std::filesystem::path& path, int how) {
  Settings s = Settings::defaults();
  loadSettings(path, s);
  s.enabled = how == 2 ? !s.enabled : how == 1;
  return saveSettings(path, s) ? 0 : 1;
}

class App {
 public:
  int run(HINSTANCE instance, const Options& options);

 private:
  static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  LRESULT handle(UINT msg, WPARAM wParam, LPARAM lParam);
  void openSettings(SettingsPage page);
  void changeSettings(const Settings& s, bool save = true);
  void reloadFromFile();
  void saveNow();
  void applyAppearance();
  bool setRunAsAdmin(bool on);
  bool setAutostartFromUi(bool on);
  void openSettingsFolder();
  void trimMemoryLater();
  void showMenu(POINT at);
  void updateTray();
  const wchar_t* tooltip() const;

  HINSTANCE instance_ = nullptr;
  HWND hwnd_ = nullptr;
  std::filesystem::path path_;
  Settings settings_;
  PadInfo pad_;
  bool warnedNoPad_ = false;
  UINT taskbarCreated_ = 0;
  std::unique_ptr<ActionWorker> worker_;
  std::unique_ptr<InputService> input_;
  std::unique_ptr<SettingsWindow> window_;
  TrayIcon tray_;
  Osd osd_;
  FolderWatcher watcher_;
  bool savePending_ = false;  // a change waits for kSaveTimer to be written
};

int App::run(HINSTANCE instance, const Options& options) {
  instance_ = instance;
  bool movedFromOldName = false;
  path_ = settingsFilePath(movedFromOldName);
  // An empty settings.ini (as shipped in the portable zip) counts as a first run too.
  std::error_code ec;
  const bool emptyFile = std::filesystem::file_size(path_, ec) == 0 && !ec;
  const bool firstRun = !loadSettings(path_, settings_) || emptyFile;
  if (firstRun) settings_ = Settings::defaults();
  if (firstRun || movedFromOldName) saveSettings(path_, settings_);  // rewrites the header too

  // Admin mode: hand over to an elevated copy. If Windows or the user says no,
  // carry on without admin rights.
  bool elevationDeclined = false;
  if (settings_.runAsAdmin && !isElevated()) {
    std::wstring args = options.background ? L"--background" : L"";
    if (options.showSettings) args += L" --settings";
    args += L" --replace " + std::to_wstring(GetCurrentProcessId());
    if (relaunchElevated(nullptr, args) == Relaunch::Started) return 0;
    elevationDeclined = true;
  }
  // Keep "Start with Windows" in the form that suits the mode.
  if (isElevated()) {
    if (settings_.runAsAdmin && autostartEnabled() && !elevatedAutostartEnabled())
      setAutostart(true, true);
    else if (!settings_.runAsAdmin && elevatedAutostartEnabled())
      setAutostart(true, false);
  }

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = wndProc;
  wc.hInstance = instance;
  wc.lpszClassName = mainClass();
  RegisterClassExW(&wc);
  hwnd_ = CreateWindowExW(0, mainClass(), L"touchi", WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
                          nullptr, instance, this);
  if (!hwnd_) return 1;
  taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
  if (isElevated()) {
    // Explorer and a second launch run without admin rights; let their messages through.
    for (UINT msg : {taskbarCreated_, WM_TOUCHI_SHOWSETTINGS, WM_TOUCHI_TRAY, WM_TOUCHI_QUIT,
                     WM_TOUCHI_SETENABLED})
      ChangeWindowMessageFilterEx(hwnd_, msg, MSGFLT_ALLOW, nullptr);
  }

  osd_.create(instance);
  applyAppearance();
  worker_ = std::make_unique<ActionWorker>(hwnd_);
  worker_->start();
  input_ = std::make_unique<InputService>(hwnd_, *worker_);

  SettingsHooks hooks;
  hooks.changed = [this](const Settings& s) { changeSettings(s); };
  hooks.openChanged = [this](bool open) {
    input_->setLiveView(open);
    if (!open) trimMemoryLater();
  };
  hooks.previewPopup = [this](const OsdInfo& info) { osd_.show(info); };
  hooks.autostartEnabled = [] { return autostartEnabled(); };
  hooks.setAutostart = [this](bool on) { return setAutostartFromUi(on); };
  hooks.setRunAsAdmin = [this](bool on) { return setRunAsAdmin(on); };
  hooks.openSettingsFolder = [this] { openSettingsFolder(); };
  window_ = std::make_unique<SettingsWindow>(instance, path_, std::move(hooks));

  if (!input_->start(settings_)) {
    MessageBoxW(nullptr,
                L"touchi couldn't start listening to the touchpad, so edge gestures "
                L"won't work.",
                L"touchi", MB_OK | MB_ICONERROR);
  }
  tray_.add(hwnd_, WM_TOUCHI_TRAY, tooltip(), !settings_.enabled);
  // Hand edits to the settings file apply at once.
  watcher_.start(path_.parent_path(), hwnd_, WM_TOUCHI_FILECHANGED);
  if (elevationDeclined) {
    tray_.notify(L"Running without admin rights",
                 L"Gestures that press keys won't reach apps running as administrator. You can "
                 L"turn admin mode off in Settings > General.");
  }
  if (options.showSettings || (firstRun && !options.background)) openSettings(options.page);
  else trimMemoryLater();

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK App::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    static_cast<App*>(cs->lpCreateParams)->hwnd_ = hwnd;
  }
  auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->handle(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT App::handle(UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == taskbarCreated_ && taskbarCreated_ != 0) {  // Explorer restarted
    tray_.add(hwnd_, WM_TOUCHI_TRAY, tooltip(), !settings_.enabled);
    return 0;
  }
  switch (msg) {
    case WM_TOUCHI_TRAY:
      switch (LOWORD(lParam)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
          openSettings(SettingsPage::Edges);
          break;
        case WM_CONTEXTMENU:
          showMenu({GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)});
          break;
      }
      return 0;

    case WM_TOUCHI_SHOWSETTINGS:
      openSettings(SettingsPage::Edges);
      return 0;

    case WM_TOUCHI_QUIT:
      DestroyWindow(hwnd_);
      return 0;

    case WM_TOUCHI_FILECHANGED:
      SetTimer(hwnd_, kReloadTimer, kReloadDelayMs, nullptr);  // once the writing settles
      return 0;

    case WM_TOUCHI_SETENABLED: {
      Settings s = settings_;
      s.enabled = wParam == 2 ? !s.enabled : wParam == 1;
      changeSettings(s);
      window_->setSettings(settings_);
      saveNow();
      if (!window_->isOpen()) trimMemoryLater();
      return 0;
    }

    case WM_TOUCHI_OSD: {
      OsdInfo info;
      if (worker_->takeOsd(info) && settings_.popup.show) osd_.show(info);
      return 0;
    }

    case WM_TOUCHI_LIVE: {
      std::unique_ptr<LiveFrame> frame(reinterpret_cast<LiveFrame*>(lParam));
      if (window_->isOpen()) window_->setLiveFrame(*frame);
      return 0;
    }

    case WM_TOUCHI_PADINFO: {
      std::unique_ptr<PadInfo> info(reinterpret_cast<PadInfo*>(lParam));
      pad_ = *info;
      window_->setPadInfo(pad_);
      if (!pad_.present && !warnedNoPad_) {
        warnedNoPad_ = true;
        tray_.notify(L"No precision touchpad found",
                     L"Edge gestures need a Windows Precision Touchpad. They'll start working "
                     L"if one is connected.");
      }
      return 0;
    }

    case WM_TIMER:
      if (wParam == kSaveTimer) saveNow();
      if (wParam == kReloadTimer) {
        KillTimer(hwnd_, kReloadTimer);
        reloadFromFile();
      }
      if (wParam == kTrimTimer) {
        // touchi mostly waits in the background: hand back the memory that
        // starting up or the settings window used. It returns if it's needed.
        KillTimer(hwnd_, kTrimTimer);
        if (!window_->isOpen()) SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_MAX, SIZE_MAX);
      }
      return 0;

    case WM_SETTINGCHANGE:
      // Light/dark switch: the tray icon follows the taskbar, the popup and menus the app.
      if (lParam && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
        updateTray();
        applyAppearance();
      }
      break;

    case WM_DWMCOLORIZATIONCOLORCHANGED:  // accent colour
      applyAppearance();
      break;

    case WM_DESTROY:
      watcher_.stop();
      saveNow();
      window_->close();
      input_->stop();
      worker_->stop();
      tray_.remove();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void App::openSettings(SettingsPage page) {
  window_->showPage(page);
  window_->show(settings_, pad_);
}

void App::changeSettings(const Settings& s, bool save) {
  const bool enabledChanged = s.enabled != settings_.enabled;
  settings_ = s;
  input_->applySettings(settings_);
  if (save) {
    SetTimer(hwnd_, kSaveTimer, kSaveDelayMs, nullptr);
    savePending_ = true;
  }
  if (enabledChanged) updateTray();
  applyAppearance();
  if (!settings_.popup.show) osd_.hide();
}

void App::saveNow() {
  KillTimer(hwnd_, kSaveTimer);
  savePending_ = false;
  saveSettings(path_, settings_);
}

// The settings file changed on disk: someone edited it, or "touchi --disable"
// ran while this copy was busy. Our own saves read back the same and change
// nothing.
void App::reloadFromFile() {
  if (savePending_) return;  // ours is about to be written over it anyway
  std::error_code ec;
  if (std::filesystem::file_size(path_, ec) == 0 || ec) return;  // half-written, or gone
  Settings loaded = Settings::defaults();
  if (!loadSettings(path_, loaded)) return;
  // Admin mode needs a restart and a prompt: only the settings window switches it.
  loaded.runAsAdmin = settings_.runAsAdmin;
  if (loaded == settings_) return;
  changeSettings(loaded, false);  // leave the file as they wrote it
  window_->setSettings(settings_);
  if (!window_->isOpen()) trimMemoryLater();
}

void App::applyAppearance() {
  osd_.configure(settings_.popup, appUsesDarkTheme(settings_.theme));
  applyMenuTheme(settings_.theme);
}

bool App::setRunAsAdmin(bool on) {
  if (on == settings_.runAsAdmin) return true;
  Settings s = settings_;
  s.runAsAdmin = on;
  if (on && !isElevated()) {
    // Save first: the elevated copy reads the file when it starts.
    changeSettings(s);
    saveNow();
    const std::wstring args =
        L"--settings --page general --replace " + std::to_wstring(GetCurrentProcessId());
    if (relaunchElevated(window_->hwnd(), args) == Relaunch::Started) {
      PostMessageW(hwnd_, WM_CLOSE, 0, 0);  // the elevated copy waits for this one to exit
      return true;
    }
    s.runAsAdmin = false;
    changeSettings(s);
    saveNow();
    return false;
  }
  changeSettings(s);
  if (autostartEnabled()) setAutostart(true, on && isElevated());
  return true;
}

bool App::setAutostartFromUi(bool on) {
  // The scheduled-task form needs admin rights to set up; without them, fall
  // back to the Run key and the app asks for elevation when it starts.
  const bool asAdmin = settings_.runAsAdmin && isElevated();
  return setAutostart(on, asAdmin) || (on && asAdmin && setAutostart(true, false));
}

void App::trimMemoryLater() { SetTimer(hwnd_, kTrimTimer, kTrimDelayMs, nullptr); }

void App::openSettingsFolder() {
  const std::wstring args = L"/select,\"" + path_.wstring() + L"\"";
  ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void App::showMenu(POINT at) {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, kMenuSettings, L"Settings\u2026");
  AppendMenuW(menu, MF_STRING | (settings_.enabled ? MF_CHECKED : 0), kMenuEnabled,
              L"Edge gestures on");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kMenuQuit, L"Quit");
  SetMenuDefaultItem(menu, kMenuSettings, FALSE);

  SetForegroundWindow(hwnd_);  // so the menu closes when clicking elsewhere
  const UINT command = TrackPopupMenuEx(
      menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, at.x, at.y, hwnd_,
      nullptr);
  DestroyMenu(menu);
  PostMessageW(hwnd_, WM_NULL, 0, 0);

  switch (command) {
    case kMenuSettings:
      openSettings(SettingsPage::Edges);
      break;
    case kMenuEnabled: {
      Settings s = settings_;
      s.enabled = !s.enabled;
      changeSettings(s);
      window_->setSettings(settings_);
      break;
    }
    case kMenuQuit:
      DestroyWindow(hwnd_);
      break;
  }
}

const wchar_t* App::tooltip() const {
  return settings_.enabled ? L"touchi: edge gestures on"
                           : L"touchi: edge gestures off";
}

void App::updateTray() { tray_.update(tooltip(), !settings_.enabled); }

// The manifest is embedded as resource 2 (resource 1 is MinGW's default
// manifest), so the common-controls v6 look for message boxes and the colour
// picker has to be switched on by hand.
void enableVisualStyles() {
  ACTCTXW ctx{};
  ctx.cbSize = sizeof ctx;
  ctx.dwFlags = ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID;
  ctx.hModule = GetModuleHandleW(nullptr);
  ctx.lpResourceName = MAKEINTRESOURCEW(2);
  HANDLE handle = CreateActCtxW(&ctx);
  ULONG_PTR cookie = 0;
  if (handle != INVALID_HANDLE_VALUE) ActivateActCtx(handle, &cookie);
}

SettingsPage parsePage(const wchar_t* name) {
  if (_wcsicmp(name, L"popup") == 0) return SettingsPage::Popup;
  if (_wcsicmp(name, L"general") == 0) return SettingsPage::General;
  if (_wcsicmp(name, L"about") == 0) return SettingsPage::About;
  return SettingsPage::Edges;
}

}  // namespace
}  // namespace touchi

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  touchi::enableVisualStyles();

  touchi::Options options;
  int argc = 0;
  if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i < argc; ++i) {
      if (wcscmp(argv[i], L"--background") == 0) options.background = true;
      if (wcscmp(argv[i], L"--settings") == 0) options.showSettings = true;
      if (wcscmp(argv[i], L"--page") == 0 && i + 1 < argc) {
        options.page = touchi::parsePage(argv[++i]);
        options.showSettings = true;
      }
      if (wcscmp(argv[i], L"--replace") == 0 && i + 1 < argc)
        options.replacePid = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
      if (wcscmp(argv[i], L"--quit") == 0) options.quit = true;
      if (wcscmp(argv[i], L"--uninstall") == 0) options.uninstall = true;
      if (wcscmp(argv[i], L"--disable") == 0) options.setEnabled = 0;
      if (wcscmp(argv[i], L"--enable") == 0) options.setEnabled = 1;
      if (wcscmp(argv[i], L"--toggle") == 0) options.setEnabled = 2;
    }
    LocalFree(argv);
  }
  if (options.uninstall) return touchi::uninstall();
  if (options.quit) return touchi::quitRunningCopy() ? 0 : 1;
  // Gestures on or off from a script or shortcut: tell the running copy, or
  // change the file for the next start.
  if (options.setEnabled >= 0) {
    if (HWND other = FindWindowW(touchi::mainClass(), nullptr)) {
      PostMessageW(other, touchi::WM_TOUCHI_SETENABLED, static_cast<WPARAM>(options.setEnabled), 0);
      return 0;
    }
    bool moved = false;
    return touchi::setEnabledInFile(touchi::settingsFilePath(moved), options.setEnabled);
  }

  // Taking over from a copy that's quitting (it relaunched itself as administrator).
  if (options.replacePid != 0) {
    if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, options.replacePid)) {
      WaitForSingleObject(old, 15000);
      CloseHandle(old);
    }
  }

  // One copy at a time. Launching it again opens the running copy's settings.
  const std::wstring mutexName = L"Local\\touchi.instance" + touchi::instanceSuffix();
  HANDLE mutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    if (!options.background) {
      if (HWND other = FindWindowW(touchi::mainClass(), nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        PostMessageW(other, touchi::WM_TOUCHI_SHOWSETTINGS, 0, 0);
      }
    }
    if (mutex) CloseHandle(mutex);
    return 0;
  }

  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
                       RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
  Gdiplus::GdiplusStartupInput gdiplusInput;
  ULONG_PTR gdiplusToken = 0;
  Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);

  int code = 0;
  {
    touchi::App app;
    code = app.run(instance, options);
  }

  Gdiplus::GdiplusShutdown(gdiplusToken);
  CoUninitialize();
  if (mutex) CloseHandle(mutex);
  return code;
}
