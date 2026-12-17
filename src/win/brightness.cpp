#include "win/brightness.hpp"

#include <highlevelmonitorconfigurationapi.h>
#include <oleauto.h>
#include <wbemidl.h>

#include <algorithm>
#include <cmath>

namespace touchi {
namespace {

class Bstr {
 public:
  explicit Bstr(const wchar_t* s) : b_(SysAllocString(s)) {}
  ~Bstr() { SysFreeString(b_); }
  Bstr(const Bstr&) = delete;
  Bstr& operator=(const Bstr&) = delete;
  operator BSTR() const { return b_; }

 private:
  BSTR b_;
};

template <class T>
void release(T*& p) {
  if (p) p->Release();
  p = nullptr;
}

bool isInternalTechnology(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY t) {
  return t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
         t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
         t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED ||
         t == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS;
}

}  // namespace

bool isInternalDisplay(HMONITOR monitor) {
  MONITORINFOEXW mi{};
  mi.cbSize = sizeof mi;
  if (!GetMonitorInfoW(monitor, &mi)) return false;

  UINT32 pathCount = 0, modeCount = 0;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
    return false;
  std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
  std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
  if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount,
                         modes.data(), nullptr) != ERROR_SUCCESS)
    return false;

  for (UINT32 i = 0; i < pathCount; ++i) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    source.header.size = sizeof source;
    source.header.adapterId = paths[i].sourceInfo.adapterId;
    source.header.id = paths[i].sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) continue;
    if (wcscmp(source.viewGdiDeviceName, mi.szDevice) != 0) continue;
    if (isInternalTechnology(paths[i].targetInfo.outputTechnology)) return true;
  }
  return false;
}

BrightnessControl::~BrightnessControl() {
  close();
  release(wmiParams_);
  release(wmi_);
}

bool BrightnessControl::open(POINT cursor, double& level) {
  close();
  HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  const bool internal = isInternalDisplay(monitor);
  if (!internal && openDdc(monitor, level)) return true;
  int percent = 0;
  if (wmiGet(percent)) {
    method_ = Method::Wmi;
    lastPercent_ = percent;
    level = percent / 100.0;
    return true;
  }
  return internal && openDdc(monitor, level);
}

bool BrightnessControl::set(double level) {
  level = std::clamp(level, 0.0, 1.0);
  switch (method_) {
    case Method::Wmi: {
      const int percent = static_cast<int>(std::lround(level * 100));
      if (percent == lastPercent_) return true;
      if (!wmiSet(percent)) return false;
      lastPercent_ = percent;
      return true;
    }
    case Method::Ddc: {
      const DWORD value = ddcMin_ + static_cast<DWORD>(std::lround(level * (ddcMax_ - ddcMin_)));
      if (value == ddcLast_) return true;
      bool ok = false;
      for (const PHYSICAL_MONITOR& m : monitors_)
        ok = SetMonitorBrightness(m.hPhysicalMonitor, value) || ok;
      ddcLast_ = value;
      return ok;
    }
    case Method::None:
      break;
  }
  return false;
}

void BrightnessControl::close() {
  if (!monitors_.empty())
    DestroyPhysicalMonitors(static_cast<DWORD>(monitors_.size()), monitors_.data());
  monitors_.clear();
  method_ = Method::None;
}

bool BrightnessControl::openDdc(HMONITOR monitor, double& level) {
  DWORD count = 0;
  if (!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &count) || count == 0) return false;
  monitors_.resize(count);
  if (!GetPhysicalMonitorsFromHMONITOR(monitor, count, monitors_.data())) {
    monitors_.clear();
    return false;
  }
  DWORD lo = 0, current = 0, hi = 0;
  if (!GetMonitorBrightness(monitors_.front().hPhysicalMonitor, &lo, &current, &hi) || hi <= lo) {
    close();
    return false;
  }
  method_ = Method::Ddc;
  ddcMin_ = lo;
  ddcMax_ = hi;
  ddcLast_ = current;
  level = double(std::clamp(current, lo, hi) - lo) / double(hi - lo);
  return true;
}

bool BrightnessControl::connectWmi() {
  if (wmi_) return true;
  IWbemLocator* locator = nullptr;
  if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                              reinterpret_cast<void**>(&locator))))
    return false;
  HRESULT hr = locator->ConnectServer(Bstr(L"ROOT\\WMI"), nullptr, nullptr, nullptr, 0, nullptr,
                                      nullptr, &wmi_);
  locator->Release();
  if (FAILED(hr)) {
    wmi_ = nullptr;
    return false;
  }
  CoSetProxyBlanket(wmi_, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                    RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
  return true;
}

bool BrightnessControl::wmiGet(int& percent) {
  if (!connectWmi()) return false;
  IEnumWbemClassObject* results = nullptr;
  if (FAILED(wmi_->ExecQuery(
          Bstr(L"WQL"), Bstr(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE"),
          WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &results)))
    return false;
  bool ok = false;
  IWbemClassObject* object = nullptr;
  ULONG returned = 0;
  if (SUCCEEDED(results->Next(WBEM_INFINITE, 1, &object, &returned)) && returned == 1) {
    VARIANT v;
    VariantInit(&v);
    if (SUCCEEDED(object->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) {
      if (v.vt == VT_UI1) percent = v.bVal, ok = true;
      else if (v.vt == VT_I4) percent = v.lVal, ok = true;
    }
    VariantClear(&v);
    object->Release();
  }
  results->Release();
  return ok;
}

bool BrightnessControl::wmiSet(int percent) {
  if (!connectWmi()) return false;
  if (wmiPath_.empty() || !wmiParams_) {
    release(wmiParams_);
    IEnumWbemClassObject* results = nullptr;
    if (FAILED(wmi_->ExecQuery(Bstr(L"WQL"),
                               Bstr(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE"),
                               WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr,
                               &results)))
      return false;
    IWbemClassObject* object = nullptr;
    ULONG returned = 0;
    if (SUCCEEDED(results->Next(WBEM_INFINITE, 1, &object, &returned)) && returned == 1) {
      VARIANT path;
      VariantInit(&path);
      if (SUCCEEDED(object->Get(L"__PATH", 0, &path, nullptr, nullptr)) && path.vt == VT_BSTR)
        wmiPath_ = path.bstrVal;
      VariantClear(&path);
      object->Release();
    }
    results->Release();
    if (wmiPath_.empty()) return false;

    IWbemClassObject* cls = nullptr;
    if (FAILED(wmi_->GetObject(Bstr(L"WmiMonitorBrightnessMethods"), 0, nullptr, &cls, nullptr)))
      return false;
    HRESULT hr = cls->GetMethod(L"WmiSetBrightness", 0, &wmiParams_, nullptr);
    cls->Release();
    if (FAILED(hr) || !wmiParams_) {
      wmiParams_ = nullptr;
      return false;
    }
  }

  IWbemClassObject* params = nullptr;
  if (FAILED(wmiParams_->SpawnInstance(0, &params))) return false;
  VARIANT brightness;
  VariantInit(&brightness);
  brightness.vt = VT_UI1;
  brightness.bVal = static_cast<BYTE>(std::clamp(percent, 0, 100));
  VARIANT timeout;
  VariantInit(&timeout);
  timeout.vt = VT_I4;
  timeout.lVal = 0;
  params->Put(L"Brightness", 0, &brightness, 0);
  params->Put(L"Timeout", 0, &timeout, 0);
  HRESULT hr = wmi_->ExecMethod(Bstr(wmiPath_.c_str()), Bstr(L"WmiSetBrightness"), 0, nullptr,
                                params, nullptr, nullptr);
  params->Release();
  if (FAILED(hr)) {  // displays may have changed: look the instance up again next time
    wmiPath_.clear();
    release(wmiParams_);
  }
  return SUCCEEDED(hr);
}

}  // namespace touchi
