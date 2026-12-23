#pragma once

#include <windows.h>

struct IAudioEndpointVolume;

namespace touchi {

// Master volume of the default playback device. The calling thread must have
// initialised COM.
class VolumeControl {
 public:
  ~VolumeControl();
  bool open(double& level, bool& muted);  // reads the current level, 0..1
  bool read(double& level, bool& muted);  // the current level again, once open
  bool set(double level, bool unmute);
  bool setMute(bool muted);
  void close();

 private:
  IAudioEndpointVolume* endpoint_ = nullptr;
};

}  // namespace touchi
