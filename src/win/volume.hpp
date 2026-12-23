#pragma once

#include <windows.h>

#include <string>
#include <vector>

struct IAudioEndpointVolume;
struct ISimpleAudioVolume;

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

// The volume of one program's sound, as in Windows' volume mixer: every audio
// session of the program, matched by file name so a browser's separate audio
// process counts too. The calling thread must have initialised COM.
class AppVolume {
 public:
  ~AppVolume();
  // `exe` as from exeKey(), e.g. "spotify.exe". False if it isn't making sound.
  bool open(const std::string& exe, double& level, bool& muted);
  bool read(double& level, bool& muted);
  bool set(double level, bool unmute);
  bool setMute(bool muted);
  void close();

 private:
  std::vector<ISimpleAudioVolume*> sessions_;
};

}  // namespace touchi
