#include "win/volume.hpp"

#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <algorithm>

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

}  // namespace touchi
