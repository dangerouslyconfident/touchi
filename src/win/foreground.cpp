#include "win/foreground.hpp"

#include <algorithm>
#include <cwctype>

#include <dwmapi.h>

#include "core/settings.hpp"
#include "win/theme.hpp"

namespace touchi {

std::wstring processPath(DWORD pid) {
  std::wstring path;
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return path;
  wchar_t buf[MAX_PATH * 2];
  DWORD size = static_cast<DWORD>(std::size(buf));
  if (QueryFullProcessImageNameW(process, 0, buf, &size)) path.assign(buf, size);
  CloseHandle(process);
  return path;
}

namespace {

bool endsWithFile(const std::wstring& path, const wchar_t* file) {
  const size_t n = wcslen(file);
  return path.size() >= n && _wcsicmp(path.c_str() + path.size() - n, file) == 0 &&
         (path.size() == n || path[path.size() - n - 1] == L'\\');
}

// A Store app's frame belongs to ApplicationFrameHost.exe; the app's own
// window is a child owned by the app's process.
DWORD hostedAppPid(HWND frame, DWORD framePid) {
  struct Search {
    DWORD framePid;
    DWORD found;
  } search{framePid, 0};
  EnumChildWindows(
      frame,
      [](HWND child, LPARAM param) -> BOOL {
        auto* s = reinterpret_cast<Search*>(param);
        DWORD pid = 0;
        GetWindowThreadProcessId(child, &pid);
        if (pid != 0 && pid != s->framePid) {
          s->found = pid;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&search));
  return search.found;
}

// `frameHost` is set when the window is a Store app's frame, which every Store
// app shares: its process says nothing about which app is inside.
std::wstring programPath(HWND window, DWORD pid, bool* frameHost = nullptr) {
  std::wstring path = processPath(pid);
  const bool host = endsWithFile(path, L"ApplicationFrameHost.exe");
  if (frameHost) *frameHost = host;
  if (host) {
    if (const DWORD app = hostedAppPid(window, pid)) {
      std::wstring hosted = processPath(app);
      if (!hosted.empty()) path = std::move(hosted);
    }
  }
  return path;
}

}  // namespace

std::wstring windowProgramPath(HWND window) {
  DWORD pid = 0;
  if (!window || !GetWindowThreadProcessId(window, &pid) || pid == 0) return {};
  return programPath(window, pid);
}

const std::string& ForegroundApp::exe() {
  HWND window = GetForegroundWindow();
  if (window == window_ && window) return exe_;
  DWORD pid = 0;
  if (window) GetWindowThreadProcessId(window, &pid);
  window_ = window;
  // Same program, another window: nothing to look up. Except for Store apps:
  // all of their frames belong to one ApplicationFrameHost process, so each
  // new frame window is looked into.
  if (pid != 0 && pid == pid_ && !frameHost_) return exe_;
  pid_ = pid;
  frameHost_ = false;
  exe_ = pid ? exeKey(narrow(programPath(window, pid, &frameHost_))) : std::string();
  return exe_;
}

std::wstring programName(const std::wstring& path) {
  std::wstring name;
  DWORD handle = 0;
  const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
  if (size > 0) {
    std::vector<BYTE> data(size);
    if (GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
      struct Translation {
        WORD language, codePage;
      };
      Translation* translations = nullptr;
      UINT bytes = 0;
      if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                         reinterpret_cast<void**>(&translations), &bytes) &&
          bytes >= sizeof(Translation)) {
        wchar_t key[64];
        swprintf(key, 64, L"\\StringFileInfo\\%04x%04x\\FileDescription",
                 translations[0].language, translations[0].codePage);
        wchar_t* text = nullptr;
        UINT length = 0;
        if (VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&text), &length) && text &&
            length > 1)
          name.assign(text, wcsnlen(text, length));
      }
    }
  }
  while (!name.empty() && std::iswspace(name.back())) name.pop_back();
  if (name.empty()) {
    const size_t slash = path.find_last_of(L"\\/");
    name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0)
      name.resize(name.size() - 4);
  }
  return name;
}

std::vector<RunningApp> runningApps() {
  std::vector<std::wstring> paths;
  EnumWindows(
      [](HWND window, LPARAM param) -> BOOL {
        auto* paths = reinterpret_cast<std::vector<std::wstring>*>(param);
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) ||
            GetWindowTextLengthW(window) == 0)
          return TRUE;
        BOOL cloaked = FALSE;  // hidden Store app frames and windows on other desktops
        if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) &&
            cloaked)
          return TRUE;
        std::wstring path = windowProgramPath(window);
        if (!path.empty()) paths->push_back(std::move(path));
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&paths));

  wchar_t self[MAX_PATH];
  const DWORD selfLength = GetModuleFileNameW(nullptr, self, MAX_PATH);
  const std::string selfKey = exeKey(narrow(std::wstring(self, selfLength)));
  std::vector<RunningApp> apps;
  std::vector<std::string> seen;
  for (const std::wstring& path : paths) {
    const std::string key = exeKey(narrow(path));
    if (key == selfKey || key == "explorer.exe" || key == "applicationframehost.exe" ||
        key == "textinputhost.exe" || key == "shellexperiencehost.exe" ||
        key == "searchhost.exe" || key == "startmenuexperiencehost.exe" ||
        std::find(seen.begin(), seen.end(), key) != seen.end())
      continue;
    seen.push_back(key);
    apps.push_back({path, programName(path)});
  }
  std::sort(apps.begin(), apps.end(), [](const RunningApp& a, const RunningApp& b) {
    return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
  });
  return apps;
}

}  // namespace touchi
