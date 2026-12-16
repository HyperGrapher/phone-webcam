// SPDX-License-Identifier: MIT
#include "audio_devices.h"

#include <windows.h>

#include <mmdeviceapi.h>
#include <propsys.h>

#include "../common/com_ptr.h"
#include "phonecam/core/audio_mixer.h"

namespace phonecam {
namespace {
// kFriendlyName, spelled out so no extra key library is needed.
const PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
}  // namespace

std::string to_utf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::vector<AudioEndpoint> list_audio_endpoints(bool capture) {
  std::vector<AudioEndpoint> out;
  ComPtr<IMMDeviceEnumerator> en;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.Put())))) return out;
  ComPtr<IMMDeviceCollection> col;
  if (FAILED(en->EnumAudioEndpoints(capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, col.Put()))) return out;
  UINT n = 0;
  col->GetCount(&n);
  for (UINT i = 0; i < n; ++i) {
    ComPtr<IMMDevice> dev;
    if (FAILED(col->Item(i, dev.Put()))) continue;
    LPWSTR id = nullptr;
    if (FAILED(dev->GetId(&id))) continue;
    AudioEndpoint ep;
    ep.id = id;
    CoTaskMemFree(id);
    ComPtr<IPropertyStore> props;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.Put()))) {
      PROPVARIANT v;
      PropVariantInit(&v);
      if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) ep.name = v.pwszVal;
      PropVariantClear(&v);
    }
    out.push_back(std::move(ep));
  }
  return out;
}

MicSetupInfo check_mic_setup() {
  const auto render = list_audio_endpoints(false);
  const auto capture = list_audio_endpoints(true);
  std::vector<std::string> rn, cn;
  for (const auto& e : render) rn.push_back(to_utf8(e.name));
  for (const auto& e : capture) cn.push_back(to_utf8(e.name));
  MicSetupInfo info;
  info.result = classify_mic_setup(rn, cn);
  if (info.result.state != MicSetup::CableMissing) {
    for (const auto& e : render) {
      if (to_utf8(e.name) == info.result.render_name) { info.render_id = e.id; break; }
    }
  }
  return info;
}

std::vector<AudioEndpoint> list_loopback_candidates() {
  std::vector<AudioEndpoint> out;
  for (auto& e : list_audio_endpoints(false)) {
    if (!is_vb_cable_name(to_utf8(e.name))) out.push_back(std::move(e));
  }
  return out;
}

std::wstring default_render_id() {
  ComPtr<IMMDeviceEnumerator> en;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.Put())))) return {};
  ComPtr<IMMDevice> dev;
  if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put()))) return {};
  LPWSTR id = nullptr;
  if (FAILED(dev->GetId(&id))) return {};
  std::wstring r = id;
  CoTaskMemFree(id);
  return r;
}

}  // namespace phonecam
