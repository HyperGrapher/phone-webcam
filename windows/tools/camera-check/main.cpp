// SPDX-License-Identifier: MIT
// PhoneCamCheck.exe: is the PhoneCam camera installed, and does it deliver pictures to a program?
// Lists the DirectShow cameras, shows the registered filter, opens PhoneCam, prints its formats,
// pulls 10 frames and saves one as PhoneCamCheck.bmp. Exit code 0 only if every step passes.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <baseclasses/streams.h>

#include "phonecam/core/image_compose.h"

// The base classes' DLL entry code wants the module's COM class table; an exe has none.
CFactoryTemplate g_Templates[1] = {};
int g_cTemplates = 0;

namespace {

const wchar_t kClsidKey[] = L"CLSID\\{D9CE2A4D-D6D3-4F7C-9B73-5E262521EF68}\\InprocServer32";
constexpr int kFramesWanted = 10;

int failures = 0;

std::string utf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

void say(const std::wstring& line) {
  std::printf("%s\n", utf8(line).c_str());
  std::fflush(stdout);
}

void fail(const std::wstring& line) {
  ++failures;
  say(L"FAILED: " + line);
}

// ---- a minimal renderer: one input pin that keeps the latest RGB24 sample ----

struct Picture {
  CCritSec lock;
  std::vector<std::uint8_t> data;
  int width = 0, height = 0;
  int frames = 0;
  HANDLE enough = CreateEventW(nullptr, TRUE, FALSE, nullptr);
};

class SinkPin : public CBasePin, public IMemInputPin {
 public:
  SinkPin(CBaseFilter* filter, CCritSec* lock, HRESULT* hr, Picture* picture)
      : CBasePin(NAME("check in"), filter, lock, hr, L"In", PINDIR_INPUT), picture_(picture) {}

  DECLARE_IUNKNOWN
  STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv) override {
    if (riid == IID_IMemInputPin) return GetInterface(static_cast<IMemInputPin*>(this), ppv);
    return CBasePin::NonDelegatingQueryInterface(riid, ppv);
  }

  HRESULT CheckMediaType(const CMediaType* mt) override {
    return *mt->Type() == MEDIATYPE_Video && *mt->Subtype() == MEDIASUBTYPE_RGB24 &&
                   *mt->FormatType() == FORMAT_VideoInfo
               ? S_OK
               : VFW_E_TYPE_NOT_ACCEPTED;
  }
  STDMETHODIMP BeginFlush() override { return S_OK; }
  STDMETHODIMP EndFlush() override { return S_OK; }

  // IMemInputPin: the source brings its own allocator.
  STDMETHODIMP GetAllocator(IMemAllocator**) override { return VFW_E_NO_ALLOCATOR; }
  STDMETHODIMP NotifyAllocator(IMemAllocator*, BOOL) override { return S_OK; }
  STDMETHODIMP GetAllocatorRequirements(ALLOCATOR_PROPERTIES*) override { return E_NOTIMPL; }
  STDMETHODIMP ReceiveCanBlock() override { return S_FALSE; }
  STDMETHODIMP ReceiveMultiple(IMediaSample** samples, long n, long* processed) override {
    for (*processed = 0; *processed < n; ++*processed) Receive(samples[*processed]);
    return S_OK;
  }
  STDMETHODIMP Receive(IMediaSample* sample) override {
    BYTE* data = nullptr;
    sample->GetPointer(&data);
    const VIDEOINFOHEADER* vih = reinterpret_cast<const VIDEOINFOHEADER*>(m_mt.Format());
    if (!data || !vih) return E_UNEXPECTED;
    CAutoLock lock(&picture_->lock);
    picture_->width = vih->bmiHeader.biWidth;
    picture_->height = vih->bmiHeader.biHeight < 0 ? -vih->bmiHeader.biHeight : vih->bmiHeader.biHeight;
    picture_->data.assign(data, data + sample->GetActualDataLength());
    if (++picture_->frames >= kFramesWanted) SetEvent(picture_->enough);
    return S_OK;
  }

 private:
  Picture* picture_;
};

class Sink : public CBaseFilter {
 public:
  Sink(HRESULT* hr, Picture* picture)
      : CBaseFilter(NAME("check sink"), nullptr, &lock_, GUID_NULL), pin_(this, &lock_, hr, picture) {}
  int GetPinCount() override { return 1; }
  CBasePin* GetPin(int n) override { return n == 0 ? &pin_ : nullptr; }

 private:
  CCritSec lock_;
  SinkPin pin_;
};

// ---- the checks ----

std::wstring device_name(IMoniker* moniker) {
  std::wstring name;
  IPropertyBag* bag = nullptr;
  if (SUCCEEDED(moniker->BindToStorage(nullptr, nullptr, IID_IPropertyBag, reinterpret_cast<void**>(&bag)))) {
    VARIANT v;
    VariantInit(&v);
    if (SUCCEEDED(bag->Read(L"FriendlyName", &v, nullptr)) && v.vt == VT_BSTR) name = v.bstrVal;
    VariantClear(&v);
    bag->Release();
  }
  return name;
}

IMoniker* list_cameras() {
  say(L"Cameras seen by DirectShow:");
  IMoniker* found = nullptr;
  ICreateDevEnum* devices = nullptr;
  IEnumMoniker* monikers = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum,
                                 reinterpret_cast<void**>(&devices))) &&
      devices->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &monikers, 0) == S_OK) {
    IMoniker* m = nullptr;
    while (monikers->Next(1, &m, nullptr) == S_OK) {
      const std::wstring name = device_name(m);
      say(L"  " + name);
      if (!found && name == L"PhoneCam") {
        found = m;
      } else {
        m->Release();
      }
    }
  }
  if (monikers) monikers->Release();
  if (devices) devices->Release();
  if (!found) fail(L"PhoneCam is not in the list. Run register.cmd.");
  return found;
}

void check_registration() {
  wchar_t path[32768] = {};
  DWORD size = sizeof(path);
  if (RegGetValueW(HKEY_CLASSES_ROOT, kClsidKey, nullptr, RRF_RT_REG_SZ, nullptr, path, &size) != ERROR_SUCCESS) {
    fail(L"the camera filter is not registered. Run register.cmd.");
    return;
  }
  say(std::wstring(L"Registered filter: ") + path);
  if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
    fail(L"that file does not exist. Run register.cmd again.");
  }
}

IPin* output_pin(IBaseFilter* filter) {
  IEnumPins* pins = nullptr;
  IPin* found = nullptr;
  if (FAILED(filter->EnumPins(&pins))) return nullptr;
  IPin* pin = nullptr;
  while (!found && pins->Next(1, &pin, nullptr) == S_OK) {
    PIN_DIRECTION dir;
    if (SUCCEEDED(pin->QueryDirection(&dir)) && dir == PINDIR_OUTPUT) {
      found = pin;
    } else {
      pin->Release();
    }
  }
  pins->Release();
  return found;
}

void print_caps(IPin* pin) {
  IAMStreamConfig* config = nullptr;
  int count = 0, size = 0;
  if (FAILED(pin->QueryInterface(IID_IAMStreamConfig, reinterpret_cast<void**>(&config))) ||
      FAILED(config->GetNumberOfCapabilities(&count, &size)) || count <= 0 ||
      size != sizeof(VIDEO_STREAM_CONFIG_CAPS)) {
    fail(L"PhoneCam does not report its formats");
  } else {
    say(L"Formats:");
    for (int i = 0; i < count; ++i) {
      AM_MEDIA_TYPE* mt = nullptr;
      VIDEO_STREAM_CONFIG_CAPS caps{};
      if (config->GetStreamCaps(i, &mt, reinterpret_cast<BYTE*>(&caps)) != S_OK) continue;
      const VIDEOINFOHEADER* v = reinterpret_cast<const VIDEOINFOHEADER*>(mt->pbFormat);
      const int fps = v->AvgTimePerFrame > 0 ? static_cast<int>(10000000 / v->AvgTimePerFrame) : 0;
      say(L"  " + std::to_wstring(v->bmiHeader.biWidth) + L"x" + std::to_wstring(v->bmiHeader.biHeight) +
          L" RGB24 " + std::to_wstring(fps) + L" fps");
      DeleteMediaType(mt);
    }
  }
  if (config) config->Release();
}

bool save_bmp(const std::wstring& path, const Picture& p) {
  BITMAPINFOHEADER info{};
  info.biSize = sizeof(info);
  info.biWidth = p.width;
  info.biHeight = p.height;
  info.biPlanes = 1;
  info.biBitCount = 24;
  info.biSizeImage = static_cast<DWORD>(p.data.size());
  BITMAPFILEHEADER file{};
  file.bfType = 0x4D42;
  file.bfOffBits = sizeof(file) + sizeof(info);
  file.bfSize = file.bfOffBits + info.biSizeImage;
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  const bool ok = WriteFile(f, &file, sizeof(file), &n, nullptr) && WriteFile(f, &info, sizeof(info), &n, nullptr) &&
                  WriteFile(f, p.data.data(), info.biSizeImage, &n, nullptr);
  CloseHandle(f);
  return ok;
}

// True when the picture is the filter's built-in "no source" one.
bool is_no_source(const Picture& p) {
  std::vector<std::uint8_t> top_down(static_cast<std::size_t>(p.width) * p.height * 3);
  phonecam::render_no_source(top_down.data(), p.width, p.height);
  std::vector<std::uint8_t> dib(phonecam::dib_size(p.width, p.height), 0);
  phonecam::compose_dib(top_down.data(), p.width, p.height, dib.data(), p.width, p.height);
  return dib.size() == p.data.size() && std::memcmp(dib.data(), p.data.data(), dib.size()) == 0;
}

void pull_frames(IBaseFilter* source, IPin* out) {
  static Picture picture;  // the sink's pin refers to it until the graph is gone
  IGraphBuilder* graph = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_IGraphBuilder,
                              reinterpret_cast<void**>(&graph)))) {
    fail(L"could not create a DirectShow graph");
    return;
  }
  HRESULT hr = S_OK;
  Sink* sink = new Sink(&hr, &picture);
  sink->AddRef();
  IMediaControl* control = nullptr;
  if (FAILED(hr) || FAILED(graph->AddFilter(source, L"PhoneCam")) || FAILED(graph->AddFilter(sink, L"Check")) ||
      FAILED(graph->ConnectDirect(out, sink->GetPin(0), nullptr)) ||
      FAILED(graph->QueryInterface(IID_IMediaControl, reinterpret_cast<void**>(&control))) ||
      FAILED(control->Run())) {
    fail(L"could not start the camera");
  } else {
    WaitForSingleObject(picture.enough, 8000);
    control->Stop();
    CAutoLock lock(&picture.lock);
    if (picture.frames < kFramesWanted) {
      fail(L"only " + std::to_wstring(picture.frames) + L" of " + std::to_wstring(kFramesWanted) + L" frames arrived");
    } else {
      say(L"Frames: " + std::to_wstring(picture.frames) + L" received, " + std::to_wstring(picture.width) + L"x" +
          std::to_wstring(picture.height));
      say(is_no_source(picture) ? L"Picture: no source (the camera works; nothing is being sent to it)"
                                : L"Picture: live");
      wchar_t temp[MAX_PATH] = L"";
      std::wstring path = L"PhoneCamCheck.bmp";
      if (!save_bmp(path, picture)) {
        GetTempPathW(MAX_PATH, temp);
        path = std::wstring(temp) + L"PhoneCamCheck.bmp";
        if (!save_bmp(path, picture)) path.clear();
      }
      if (path.empty()) {
        fail(L"could not save a picture");
      } else {
        wchar_t full[MAX_PATH] = L"";
        GetFullPathNameW(path.c_str(), MAX_PATH, full, nullptr);
        say(std::wstring(L"Saved: ") + full);
      }
    }
  }
  if (control) control->Release();
  graph->Release();
  sink->Release();
}

}  // namespace

int wmain() {
  SetConsoleOutputCP(CP_UTF8);
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  say(sizeof(void*) == 8 ? L"PhoneCam camera check (64-bit)" : L"PhoneCam camera check (32-bit)");
  IMoniker* camera = list_cameras();
  check_registration();
  if (camera) {
    IBaseFilter* filter = nullptr;
    if (FAILED(camera->BindToObject(nullptr, nullptr, IID_IBaseFilter, reinterpret_cast<void**>(&filter)))) {
      fail(L"PhoneCam could not be opened. Run register.cmd again.");
    } else if (IPin* out = output_pin(filter)) {
      print_caps(out);
      pull_frames(filter, out);
      out->Release();
    } else {
      fail(L"PhoneCam has no output");
    }
    if (filter) filter->Release();
    camera->Release();
  }
  say(failures ? L"Result: PROBLEMS FOUND" : L"Result: OK");
  CoUninitialize();
  return failures ? 1 : 0;
}
