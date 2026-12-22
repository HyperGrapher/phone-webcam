// SPDX-License-Identifier: MIT
#include "wasapi_render.h"

#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>

#include <vector>

#include "../common/com_ptr.h"

namespace phonecam {

bool WasapiRender::open(const std::wstring& endpoint_id, PullFn pull) {
  close();
  id_ = endpoint_id;
  pull_ = std::move(pull);
  error_.clear();
  stop_ = false;
  failed_ = false;
  start_ok_ = false;
  ready_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  thread_ = std::thread([this, ready = ready_] { run(ready); });
  const bool signalled = WaitForSingleObject(ready_, 5000) == WAIT_OBJECT_0;
  // start_ok_ and error_ belong to the thread until it has signalled or ended.
  const bool ok = signalled && start_ok_;
  if (!ok) {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (!signalled) error_ = L"the audio device did not start in time";
  }
  CloseHandle(ready_);  // only now: a thread that was late has set it before ending
  ready_ = nullptr;
  return ok;
}

void WasapiRender::close() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  running_ = false;
}

void WasapiRender::run(HANDLE ready) {
  const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  auto fail = [&](const wchar_t* what, HRESULT hr) {
    wchar_t buf[160];
    swprintf_s(buf, L"%s (0x%08X)", what, static_cast<unsigned>(hr));
    error_ = buf;
    SetEvent(ready);
  };

  ComPtr<IMMDeviceEnumerator> en;
  ComPtr<IMMDevice> dev;
  ComPtr<IAudioClient> client;
  ComPtr<IAudioRenderClient> render;
  UINT32 buffer_frames = 0;
  HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.Put()));
  if (SUCCEEDED(hr)) hr = en->GetDevice(id_.c_str(), dev.Put());
  if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.PutVoid());
  if (FAILED(hr)) {
    fail(L"cannot open the audio device", hr);
    if (event) CloseHandle(event);
    if (com) CoUninitialize();
    return;
  }

  WAVEFORMATEX fmt{};
  fmt.wFormatTag = WAVE_FORMAT_PCM;
  fmt.nChannels = 1;
  fmt.nSamplesPerSec = 48000;
  fmt.wBitsPerSample = 16;
  fmt.nBlockAlign = 2;
  fmt.nAvgBytesPerSec = 96000;
  // AUTOCONVERTPCM lets Windows convert our mono 16-bit stream to whatever the cable runs at.
  hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                          AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                              AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                          400000 /* 40 ms in 100 ns units */, 0, &fmt, nullptr);
  if (SUCCEEDED(hr)) hr = client->SetEventHandle(event);
  if (SUCCEEDED(hr)) hr = client->GetBufferSize(&buffer_frames);
  if (SUCCEEDED(hr)) hr = client->GetService(__uuidof(IAudioRenderClient), render.PutVoid());
  if (FAILED(hr)) {
    fail(L"cannot start the audio stream", hr);
    if (event) CloseHandle(event);
    if (com) CoUninitialize();
    return;
  }

  // Start with a buffer of silence so the first callback has time to run.
  {
    BYTE* data = nullptr;
    if (SUCCEEDED(render->GetBuffer(buffer_frames, &data))) render->ReleaseBuffer(buffer_frames, AUDCLNT_BUFFERFLAGS_SILENT);
  }
  hr = client->Start();
  if (FAILED(hr)) {
    fail(L"cannot start playback", hr);
    if (event) CloseHandle(event);
    if (com) CoUninitialize();
    return;
  }
  buffer_ms_ = static_cast<int>(buffer_frames * 1000ull / 48000);
  start_ok_ = true;
  running_ = true;
  SetEvent(ready);

  DWORD task = 0;
  HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);

  while (!stop_) {
    const DWORD w = WaitForSingleObject(event, 200);
    // A device that went away may simply stop signalling, so a timeout asks it too.
    if (w != WAIT_OBJECT_0 && w != WAIT_TIMEOUT) break;
    UINT32 padding = 0;
    hr = client->GetCurrentPadding(&padding);
    if (FAILED(hr)) {  // AUDCLNT_E_DEVICE_INVALIDATED: the cable was removed or its driver restarted
      failed_ = true;
      break;
    }
    const UINT32 frames = buffer_frames - padding;
    if (frames == 0) continue;
    BYTE* data = nullptr;
    hr = render->GetBuffer(frames, &data);
    if (FAILED(hr)) {
      failed_ = true;
      break;
    }
    pull_(reinterpret_cast<std::int16_t*>(data), frames);
    render->ReleaseBuffer(frames, 0);
  }

  client->Stop();
  if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
  running_ = false;
  render.Reset();
  client.Reset();
  dev.Reset();
  en.Reset();
  if (event) CloseHandle(event);
  if (com) CoUninitialize();
}

}  // namespace phonecam
