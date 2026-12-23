#include "win/volume.hpp"

#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <algorithm>

#include "core/settings.hpp"
#include "win/foreground.hpp"
#include "win/theme.hpp"

namespace touchi {

VolumeControl::~VolumeControl() { close(); }

bool VolumeControl::open(double& level, bool& muted) {
  close();
  IMMDeviceEnumerator* enumerator = nullptr;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                              __uuidof(IMMDeviceEnumerator),
                              reinterpret_cast<void**>(&enumerator))))
    return false;
  IMMDevice* device = nullptr;
  HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
  enumerator->Release();
  if (FAILED(hr)) return false;
  hr = device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                        reinterpret_cast<void**>(&endpoint_));
  device->Release();
  if (FAILED(hr)) {
    endpoint_ = nullptr;
    return false;
  }
  if (!read(level, muted)) {
    close();
    return false;
  }
  return true;
}

bool VolumeControl::read(double& level, bool& muted) {
  if (!endpoint_) return false;
  float scalar = 0;
  BOOL mute = FALSE;
  if (FAILED(endpoint_->GetMasterVolumeLevelScalar(&scalar))) return false;
  endpoint_->GetMute(&mute);
  level = scalar;
  muted = mute != FALSE;
  return true;
}

bool VolumeControl::set(double level, bool unmute) {
  if (!endpoint_) return false;
  const float scalar = static_cast<float>(std::clamp(level, 0.0, 1.0));
  const bool ok = SUCCEEDED(endpoint_->SetMasterVolumeLevelScalar(scalar, nullptr));
  if (unmute) endpoint_->SetMute(FALSE, nullptr);
  return ok;
}

bool VolumeControl::setMute(bool muted) {
  return endpoint_ && SUCCEEDED(endpoint_->SetMute(muted ? TRUE : FALSE, nullptr));
}

void VolumeControl::close() {
  if (endpoint_) endpoint_->Release();
  endpoint_ = nullptr;
}

AppVolume::~AppVolume() { close(); }

bool AppVolume::open(const std::string& exe, double& level, bool& muted) {
  close();
  if (exe.empty()) return false;
  IMMDeviceEnumerator* enumerator = nullptr;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                              __uuidof(IMMDeviceEnumerator),
                              reinterpret_cast<void**>(&enumerator))))
    return false;
  IMMDevice* device = nullptr;
  HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
  enumerator->Release();
  if (FAILED(hr)) return false;
  IAudioSessionManager2* manager = nullptr;
  hr = device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                        reinterpret_cast<void**>(&manager));
  device->Release();
  if (FAILED(hr)) return false;
  IAudioSessionEnumerator* sessions = nullptr;
  hr = manager->GetSessionEnumerator(&sessions);
  manager->Release();
  if (FAILED(hr)) return false;

  int count = 0;
  sessions->GetCount(&count);
  for (int i = 0; i < count; ++i) {
    IAudioSessionControl* control = nullptr;
    if (FAILED(sessions->GetSession(i, &control))) continue;
    IAudioSessionControl2* control2 = nullptr;
    DWORD pid = 0;
    if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2),
                                          reinterpret_cast<void**>(&control2)))) {
      if (control2->IsSystemSoundsSession() != S_OK) control2->GetProcessId(&pid);
      control2->Release();
    }
    if (pid != 0 && exeKey(narrow(processPath(pid))) == exe) {
      ISimpleAudioVolume* volume = nullptr;
      if (SUCCEEDED(control->QueryInterface(__uuidof(ISimpleAudioVolume),
                                            reinterpret_cast<void**>(&volume))))
        sessions_.push_back(volume);
    }
    control->Release();
  }
  sessions->Release();
  if (!read(level, muted)) {
    close();
    return false;
  }
  return true;
}

bool AppVolume::read(double& level, bool& muted) {
  if (sessions_.empty()) return false;
  float scalar = 0;
  BOOL mute = FALSE;
  if (FAILED(sessions_.front()->GetMasterVolume(&scalar))) return false;
  sessions_.front()->GetMute(&mute);
  level = scalar;
  muted = mute != FALSE;
  return true;
}

bool AppVolume::set(double level, bool unmute) {
  const float scalar = static_cast<float>(std::clamp(level, 0.0, 1.0));
  bool ok = false;
  for (ISimpleAudioVolume* v : sessions_) {
    ok = SUCCEEDED(v->SetMasterVolume(scalar, nullptr)) || ok;
    if (unmute) v->SetMute(FALSE, nullptr);
  }
  return ok;
}

bool AppVolume::setMute(bool muted) {
  bool ok = false;
  for (ISimpleAudioVolume* v : sessions_) ok = SUCCEEDED(v->SetMute(muted ? TRUE : FALSE, nullptr)) || ok;
  return ok;
}

void AppVolume::close() {
  for (ISimpleAudioVolume* v : sessions_) v->Release();
  sessions_.clear();
}

}  // namespace touchi
