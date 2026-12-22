// SPDX-License-Identifier: MIT
#include "wasapi_loopback.h"

#include <audioclient.h>
#include <avrt.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>

#include <vector>

#include "../common/com_ptr.h"
#include "phonecam/core/audio_mixer.h"

namespace phonecam {

bool WasapiLoopback::open(const std::wstring& endpoint_id, Sink sink) {
  close();
  id_ = endpoint_id;
  sink_ = std::move(sink);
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

void WasapiLoopback::close() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  running_ = false;
}

void WasapiLoopback::run(HANDLE ready) {
  const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  auto fail = [&](const wchar_t* what, HRESULT hr) {
    wchar_t buf[160];
    swprintf_s(buf, L"%s (0x%08X)", what, static_cast<unsigned>(hr));
    error_ = buf;
    SetEvent(ready);
  };

  ComPtr<IMMDeviceEnumerator> en;
  ComPtr<IMMDevice> dev;
  ComPtr<IAudioClient> client;
  ComPtr<IAudioCaptureClient> capture;
  WAVEFORMATEX* fmt = nullptr;
  HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.Put()));
  if (SUCCEEDED(hr)) {
    hr = id_.empty() ? en->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put()) : en->GetDevice(id_.c_str(), dev.Put());
  }
  if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.PutVoid());
  if (SUCCEEDED(hr)) hr = client->GetMixFormat(&fmt);
  if (FAILED(hr)) {
    fail(L"cannot open the output device", hr);
    if (com) CoUninitialize();
    return;
  }

  bool is_float = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
  bool is_pcm = fmt->wFormatTag == WAVE_FORMAT_PCM;
  if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->cbSize >= 22) {
    const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
    is_float = IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    is_pcm = IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM) != 0;
  }
  const int channels = fmt->nChannels, bits = fmt->wBitsPerSample, rate = static_cast<int>(fmt->nSamplesPerSec);
  const bool supported = channels >= 1 && channels <= 8 && rate >= 8000 &&
                         ((is_float && bits == 32) || (is_pcm && (bits == 16 || bits == 24 || bits == 32)));
  if (!supported) {
    CoTaskMemFree(fmt);
    fail(L"the output device uses a sound format PhoneCam cannot capture", E_FAIL);
    if (com) CoUninitialize();
    return;
  }

  hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000 /* 100 ms */, 0, fmt, nullptr);
  if (SUCCEEDED(hr)) hr = client->GetService(__uuidof(IAudioCaptureClient), capture.PutVoid());
  if (SUCCEEDED(hr)) hr = client->Start();
  if (FAILED(hr)) {
    CoTaskMemFree(fmt);
    fail(L"cannot capture the output device", hr);
    if (com) CoUninitialize();
    return;
  }
  start_ok_ = true;
  running_ = true;
  SetEvent(ready);

  DWORD task = 0;
  HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
  LinearResampler resampler(rate, 48000);
  std::vector<float> floats, mono, out;

  while (!stop_) {
    Sleep(5);  // polled: loopback event mode is unreliable on older Windows 10
    for (;;) {
      UINT32 packet = 0;
      hr = capture->GetNextPacketSize(&packet);
      if (FAILED(hr)) {  // device removed or its driver restarted
        failed_ = true;
        stop_ = true;
        break;
      }
      if (packet == 0) break;
      BYTE* data = nullptr;
      UINT32 frames = 0;
      DWORD flags = 0;
      hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
      if (FAILED(hr)) {
        failed_ = true;
        stop_ = true;
        break;
      }
      const std::size_t samples = static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels);
      floats.assign(samples, 0.0f);
      if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
        if (is_float) {
          const float* f = reinterpret_cast<const float*>(data);
          for (std::size_t i = 0; i < samples; ++i) floats[i] = f[i];
        } else if (bits == 16) {
          const auto* p = reinterpret_cast<const std::int16_t*>(data);
          for (std::size_t i = 0; i < samples; ++i) floats[i] = static_cast<float>(p[i]) / 32768.0f;
        } else if (bits == 24) {
          for (std::size_t i = 0; i < samples; ++i) {
            const std::int32_t v = (static_cast<std::int32_t>(data[i * 3 + 2]) << 24) | (data[i * 3 + 1] << 16) | (data[i * 3] << 8);
            floats[i] = static_cast<float>(v) / 2147483648.0f;
          }
        } else {
          const auto* p = reinterpret_cast<const std::int32_t*>(data);
          for (std::size_t i = 0; i < samples; ++i) floats[i] = static_cast<float>(p[i]) / 2147483648.0f;
        }
      }
      capture->ReleaseBuffer(frames);
      downmix_to_mono(floats.data(), frames, channels, mono);
      out.clear();
      resampler.process(mono.data(), mono.size(), out);
      if (!out.empty() && sink_) sink_(out.data(), out.size());
    }
  }

  client->Stop();
  if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
  running_ = false;
  CoTaskMemFree(fmt);
  capture.Reset();
  client.Reset();
  dev.Reset();
  en.Reset();
  if (com) CoUninitialize();
}

}  // namespace phonecam
