#pragma once

#include <windows.h>

#include <filesystem>
#include <thread>

namespace touchi {

// Posts `msg` to a window whenever something in a folder is written, created
// or renamed, from a thread that otherwise sleeps.
class FolderWatcher {
 public:
  ~FolderWatcher() { stop(); }

  bool start(const std::filesystem::path& folder, HWND notify, UINT msg) {
    stop();
    HANDLE change = FindFirstChangeNotificationW(
        folder.c_str(), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
    if (change == INVALID_HANDLE_VALUE) return false;
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = std::thread([change, stop = stop_, notify, msg] {
      const HANDLE handles[] = {stop, change};
      while (WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        PostMessageW(notify, msg, 0, 0);
        if (!FindNextChangeNotification(change)) break;
      }
      FindCloseChangeNotification(change);
    });
    return true;
  }

  void stop() {
    if (!thread_.joinable()) return;
    SetEvent(stop_);
    thread_.join();
    CloseHandle(stop_);
    stop_ = nullptr;
  }

 private:
  std::thread thread_;
  HANDLE stop_ = nullptr;
};

}  // namespace touchi
