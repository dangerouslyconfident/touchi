#include "win/autostart.hpp"

#include <windows.h>
#include <oleauto.h>
#include <shellapi.h>
#include <taskschd.h>

#include <algorithm>
#include <cwctype>
#include <string>

#include "win/ui/canvas.hpp"  // Com<>

namespace touchi {
namespace {

using ui::Com;

constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kValueName = L"touchi";
constexpr const wchar_t* kTaskName = L"touchi (administrator)";

std::wstring exePath() {
  wchar_t exe[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  return std::wstring(exe, n);
}

std::wstring launchCommand() { return L"\"" + exePath() + L"\" --background"; }

std::wstring lower(std::wstring s) {
  std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return std::towlower(c); });
  return s;
}

std::wstring xmlEscape(const std::wstring& s) {
  std::wstring out;
  for (wchar_t c : s) {
    switch (c) {
      case L'&': out += L"&amp;"; break;
      case L'<': out += L"&lt;"; break;
      case L'>': out += L"&gt;"; break;
      case L'"': out += L"&quot;"; break;
      default: out += c;
    }
  }
  return out;
}

class Bstr {
 public:
  explicit Bstr(const std::wstring& s) : b_(SysAllocStringLen(s.data(), static_cast<UINT>(s.size()))) {}
  ~Bstr() { SysFreeString(b_); }
  Bstr(const Bstr&) = delete;
  Bstr& operator=(const Bstr&) = delete;
  operator BSTR() const { return b_; }

 private:
  BSTR b_;
};

// DOMAIN\user for the account this process runs as.
std::wstring currentAccount() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
  BYTE buffer[256];
  DWORD size = 0;
  std::wstring account;
  if (GetTokenInformation(token, TokenUser, buffer, sizeof buffer, &size)) {
    const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer);
    wchar_t name[256], domain[256];
    DWORD nameLen = 256, domainLen = 256;
    SID_NAME_USE use;
    if (LookupAccountSidW(nullptr, user->User.Sid, name, &nameLen, domain, &domainLen, &use))
      account = std::wstring(domain) + L"\\" + name;
  }
  CloseHandle(token);
  return account;
}

bool runKeyMatches() {
  wchar_t value[1024];
  DWORD size = sizeof value;
  if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValueName, RRF_RT_REG_SZ, nullptr, value, &size) !=
      ERROR_SUCCESS)
    return false;
  return _wcsicmp(value, launchCommand().c_str()) == 0;
}

bool setRunKey(bool enabled) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                      nullptr) != ERROR_SUCCESS)
    return false;
  LSTATUS status;
  if (enabled) {
    const std::wstring command = launchCommand();
    status = RegSetValueExW(key, kValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  } else {
    status = RegDeleteValueW(key, kValueName);
    if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
  }
  RegCloseKey(key);
  return status == ERROR_SUCCESS;
}

// The Task Scheduler's root folder. COM must be initialised on this thread.
Com<ITaskFolder> taskFolder() {
  Com<ITaskService> service;
  Com<ITaskFolder> folder;
  if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                              reinterpret_cast<void**>(service.put()))))
    return folder;
  VARIANT empty;
  VariantInit(&empty);
  if (FAILED(service->Connect(empty, empty, empty, empty))) return folder;
  service->GetFolder(Bstr(L"\\"), folder.put());
  return folder;
}

bool taskMatches() {
  Com<ITaskFolder> folder = taskFolder();
  if (!folder) return false;
  Com<IRegisteredTask> task;
  if (FAILED(folder->GetTask(Bstr(kTaskName), task.put()))) return false;
  BSTR xml = nullptr;
  if (FAILED(task->get_Xml(&xml)) || !xml) return false;
  const bool matches = lower(xml).find(lower(xmlEscape(exePath()))) != std::wstring::npos;
  SysFreeString(xml);
  return matches;
}

std::wstring taskXml(const std::wstring& account, bool highest = true) {
  const std::wstring user = xmlEscape(account);
  // Runs at this user's sign-in with full rights, on battery too, with normal
  // priority (tasks default to below normal) and no time limit.
  return LR"(<?xml version="1.0" encoding="UTF-16"?>
<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <RegistrationInfo>
    <Description>Starts touchi as administrator when you sign in, so its edge gestures work in apps that run as administrator.</Description>
  </RegistrationInfo>
  <Triggers>
    <LogonTrigger>
      <Enabled>true</Enabled>
      <UserId>)" + user + LR"(</UserId>
    </LogonTrigger>
  </Triggers>
  <Principals>
    <Principal id="Author">
      <UserId>)" + user + LR"(</UserId>
      <LogonType>InteractiveToken</LogonType>
      <RunLevel>)" + std::wstring(highest ? L"HighestAvailable" : L"LeastPrivilege") + LR"(</RunLevel>
    </Principal>
  </Principals>
  <Settings>
    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
    <AllowHardTerminate>true</AllowHardTerminate>
    <StartWhenAvailable>false</StartWhenAvailable>
    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>
    <IdleSettings>
      <StopOnIdleEnd>false</StopOnIdleEnd>
      <RestartOnIdle>false</RestartOnIdle>
    </IdleSettings>
    <AllowStartOnDemand>true</AllowStartOnDemand>
    <Enabled>true</Enabled>
    <Hidden>false</Hidden>
    <RunOnlyIfIdle>false</RunOnlyIfIdle>
    <WakeToRun>false</WakeToRun>
    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>
    <Priority>4</Priority>
  </Settings>
  <Actions Context="Author">
    <Exec>
      <Command>)" + xmlEscape(exePath()) + LR"(</Command>
      <Arguments>--background</Arguments>
    </Exec>
  </Actions>
</Task>
)";
}

bool registerTask(const std::wstring& name = kTaskName, bool highest = true) {
  const std::wstring account = currentAccount();
  Com<ITaskFolder> folder = taskFolder();
  if (account.empty() || !folder) return false;
  VARIANT empty;
  VariantInit(&empty);
  Com<IRegisteredTask> task;
  return SUCCEEDED(folder->RegisterTask(Bstr(name), Bstr(taskXml(account, highest)),
                                        TASK_CREATE_OR_UPDATE, empty, empty,
                                        TASK_LOGON_INTERACTIVE_TOKEN, empty, task.put()));
}

bool deleteTask(const std::wstring& name = kTaskName) {
  Com<ITaskFolder> folder = taskFolder();
  if (!folder) return false;
  const HRESULT hr = folder->DeleteTask(Bstr(name), 0);
  return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
}

}  // namespace

bool isElevated() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  const bool elevated =
      GetTokenInformation(token, TokenElevation, &elevation, sizeof elevation, &size) &&
      elevation.TokenIsElevated != 0;
  CloseHandle(token);
  return elevated;
}

bool autostartEnabled() { return runKeyMatches() || taskMatches(); }

bool elevatedAutostartEnabled() { return taskMatches(); }

bool setAutostart(bool enabled, bool asAdmin) {
  if (!enabled) {
    const bool runOk = setRunKey(false);
    // Only an elevated process may remove the task; without one there's nothing to remove.
    const bool taskOk = !taskMatches() || deleteTask();
    return runOk && taskOk;
  }
  if (asAdmin) {
    if (!registerTask()) return false;
    setRunKey(false);
    return true;
  }
  if (!setRunKey(true)) return false;
  if (taskMatches()) deleteTask();  // best effort; a leftover task just starts a copy that exits
  return true;
}

bool removeAutostartOfThisCopy() {
  bool ok = true;
  if (runKeyMatches()) ok = setRunKey(false) && ok;
  if (taskMatches()) ok = deleteTask() && ok;
  return ok;
}

Relaunch relaunchElevated(HWND owner, const std::wstring& arguments, bool wait) {
  const std::wstring exe = exePath();
  SHELLEXECUTEINFOW info{};
  info.cbSize = sizeof info;
  info.fMask = SEE_MASK_NOASYNC | (wait ? SEE_MASK_NOCLOSEPROCESS : 0);
  info.hwnd = owner;
  info.lpVerb = L"runas";
  info.lpFile = exe.c_str();
  info.lpParameters = arguments.c_str();
  info.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&info))
    return GetLastError() == ERROR_CANCELLED ? Relaunch::Cancelled : Relaunch::Failed;
  if (info.hProcess) {
    WaitForSingleObject(info.hProcess, 60000);
    CloseHandle(info.hProcess);
  }
  return Relaunch::Started;
}

namespace autostart_test {

bool registerTask(const std::wstring& name, bool highest) { return touchi::registerTask(name, highest); }
bool deleteTask(const std::wstring& name) { return touchi::deleteTask(name); }
bool taskExists(const std::wstring& name) {
  Com<ITaskFolder> folder = taskFolder();
  Com<IRegisteredTask> task;
  return folder && SUCCEEDED(folder->GetTask(Bstr(name), task.put()));
}

}  // namespace autostart_test

}  // namespace touchi
