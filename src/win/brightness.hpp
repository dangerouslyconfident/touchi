#pragma once

#include <windows.h>
#include <physicalmonitorenumerationapi.h>

#include <string>
#include <vector>

struct IWbemServices;
struct IWbemClassObject;

namespace touchi {

// True for a laptop's built-in panel (as opposed to a monitor plugged into it).
bool isInternalDisplay(HMONITOR monitor);

// Brightness of the display under the cursor: the built-in panel through WMI,
// external monitors through DDC/CI. The calling thread must have initialised
// COM. Calls can take tens of milliseconds, so keep this off input threads.
class BrightnessControl {
 public:
  enum class Method { None, Wmi, Ddc };

  ~BrightnessControl();
  bool open(POINT cursor, double& level);  // reads the current level, 0..1
  bool set(double level);
  void close();
  Method method() const { return method_; }

 private:
  bool openDdc(HMONITOR monitor, double& level);
  bool connectWmi();
  bool wmiGet(int& percent);
  bool wmiSet(int percent);

  Method method_ = Method::None;
  int lastPercent_ = -1;

  std::vector<PHYSICAL_MONITOR> monitors_;
  DWORD ddcMin_ = 0, ddcMax_ = 100, ddcLast_ = 0;

  IWbemServices* wmi_ = nullptr;
  std::wstring wmiPath_;                   // WmiMonitorBrightnessMethods instance
  IWbemClassObject* wmiParams_ = nullptr;  // WmiSetBrightness's parameters
};

}  // namespace touchi
