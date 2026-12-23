#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace touchi {

// The program in front, as a lower-case file name like "chrome.exe", for
// per-app edge settings. Store apps (which run inside ApplicationFrameHost)
// are seen through to the app itself. Cheap to call: it only looks the program
// up again when the foreground window changes.
class ForegroundApp {
 public:
  const std::string& exe();

 private:
  HWND window_ = nullptr;
  DWORD pid_ = 0;
  bool frameHost_ = false;  // pid_ is ApplicationFrameHost, shared by every Store app
  std::string exe_;
};

// The full path of a process's program; empty if it can't be read.
std::wstring processPath(DWORD pid);

// The full path of the program a window belongs
// to, seeing through ApplicationFrameHost; empty if it can't be read.
std::wstring windowProgramPath(HWND window);

// A program with a window open now, for the settings window's "add an app" menu.
struct RunningApp {
  std::wstring path;  // full path of the .exe
  std::wstring name;  // its description ("Google Chrome"), or the file name
};
// Every program with a visible top-level window, apart from touchi and the
// shell, sorted by name, each once.
std::vector<RunningApp> runningApps();
// The description in a program's version information, or the file name without ".exe".
std::wstring programName(const std::wstring& path);

}  // namespace touchi
