#pragma once

#include <windows.h>

#include <string>

namespace touchi {

// True when this process runs as administrator (elevated).
bool isElevated();

// "Start with Windows". Normally through the current user's Run key, which
// needs no admin rights. In admin mode, through a scheduled task that starts
// the app as administrator at sign-in without asking every time; only an
// elevated process can create or remove that task.
bool autostartEnabled();         // either way, pointing at this copy of the app
bool elevatedAutostartEnabled(); // the scheduled-task way
bool setAutostart(bool enabled, bool asAdmin);
// For uninstalling: removes the Run key entry and the task, but only where they
// start this copy of the app. False if something is left, such as the task when
// this process isn't elevated.
bool removeAutostartOfThisCopy();

enum class Relaunch { Started, Cancelled, Failed };
// Starts this .exe again as administrator. Windows asks the user first. With
// `wait`, returns once that copy has finished (or after a minute).
Relaunch relaunchElevated(HWND owner, const std::wstring& arguments, bool wait = false);

// For touchi-diag's self-test: the scheduled task under another name, optionally
// without admin rights (which any user may register for themselves).
namespace autostart_test {
bool registerTask(const std::wstring& name, bool highest);
bool taskExists(const std::wstring& name);
bool deleteTask(const std::wstring& name);
}  // namespace autostart_test

}  // namespace touchi
