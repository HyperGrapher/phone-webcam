// SPDX-License-Identifier: MIT
#include "h264_decoder.h"

#include <codecapi.h>
#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfobjects.h>
#include <wmcodecdsp.h>

#include <cstring>

#include "phonecam/core/nv12.h"

namespace phonecam {

namespace {
void set_low_latency(IMFTransform* mft) {
  IMFAttributes* a = nullptr;
  if (SUCCEEDED(mft->GetAttributes(&a)) && a) {
    a->SetUINT32(MF_LOW_LATENCY, TRUE);
    a->Release();
  }
  ComPtr<ICodecAPI> api;
  if (SUCCEEDED(mft->QueryInterface(__uuidof(ICodecAPI), api.PutVoid()))) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = VARIANT_TRUE;
    api->SetValue(&CODECAPI_AVLowLatencyMode, &v);
  }
}
}  // namespace

bool H264Decoder::init(ID3D11Device* device) {
  shutdown();
  device_ = ComPtr<ID3D11Device>();
  device->AddRef();
  *device_.Put() = device;

  if (FAILED(CoCreateInstance(CLSID_CMSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER,
                              __uuidof(IMFTransform), mft_.PutVoid()))) {
    error_ = L"H.264 decoder not available (Windows N edition without the Media Feature Pack?)";
    return false;
  }
  set_low_latency(mft_.Get());

  // Hardware path: hand the MFT our D3D11 device so it decodes on the GPU.
  UINT token = 0;
  if (SUCCEEDED(MFCreateDXGIDeviceManager(&token, manager_.Put())) &&
      SUCCEEDED(manager_->ResetDevice(device_.Get(), token))) {
    ComPtr<ID3D11Multithread> mt;
    if (SUCCEEDED(device_->QueryInterface(__uuidof(ID3D11Multithread), mt.PutVoid()))) {
      mt->SetMultithreadProtected(TRUE);
    }
    if (SUCCEEDED(mft_->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
                                       reinterpret_cast<ULONG_PTR>(manager_.Get())))) {
      hardware_ = true;
    }
  }
  if (!hardware_) manager_.Reset();

  ComPtr<IMFMediaType> in;
  if (FAILED(MFCreateMediaType(in.Put()))) return false;
  in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
  in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  if (FAILED(mft_->SetInputType(0, in.Get(), 0))) {
    error_ = L"decoder rejected H.264 input type";
    return false;
  }
  // Some decoders only offer output types after the first access unit (they then answer
  // ProcessOutput with MF_E_TRANSFORM_STREAM_CHANGE and get_output renegotiates), so a
  // failure here is not fatal.
  negotiate_output();
  mft_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
  mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
  mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
  return true;
}

void H264Decoder::shutdown() {
  if (mft_) {
    mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    mft_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
  }
  mft_.Reset();
  manager_.Reset();
  sw_texture_.Reset();
  hardware_ = false;
  width_ = height_ = 0;
}

bool H264Decoder::negotiate_output() {
  for (DWORD i = 0;; ++i) {
    ComPtr<IMFMediaType> t;
    if (FAILED(mft_->GetOutputAvailableType(0, i, t.Put()))) return false;
    GUID sub{};
    if (FAILED(t->GetGUID(MF_MT_SUBTYPE, &sub)) || sub != MFVideoFormat_NV12) continue;
    if (FAILED(mft_->SetOutputType(0, t.Get(), 0))) continue;

    UINT32 w = 0, h = 0;
    MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h);
    coded_height_ = h;
    width_ = static_cast<int>(w);
    height_ = static_cast<int>(h);
    MFVideoArea area{};
    if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area),
                             sizeof(area), nullptr))) {
      if (area.Area.cx > 0 && area.Area.cy > 0) {
        width_ = area.Area.cx;
        height_ = area.Area.cy;
      }
    }
    LONG stride = 0;
    if (FAILED(t->GetUINT32(MF_MT_DEFAULT_STRIDE, reinterpret_cast<UINT32*>(&stride))) ||
        stride <= 0) {
      stride = static_cast<LONG>(w);
    }
    stride_ = static_cast<UINT>(stride);

    MFT_OUTPUT_STREAM_INFO info{};
    mft_->GetOutputStreamInfo(0, &info);
    provides_samples_ =
        (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
    return true;
  }
}

bool H264Decoder::decode(const std::uint8_t* data, std::size_t n, std::int64_t pts_us) {
  if (!mft_) return false;
  ComPtr<IMFMediaBuffer> buf;
  if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(n), buf.Put()))) return false;
  BYTE* dst = nullptr;
  if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
  std::memcpy(dst, data, n);
  buf->Unlock();
  buf->SetCurrentLength(static_cast<DWORD>(n));
  ComPtr<IMFSample> sample;
  if (FAILED(MFCreateSample(sample.Put()))) return false;
  sample->AddBuffer(buf.Get());
  sample->SetSampleTime(pts_us * 10);  // 100 ns units
  HRESULT hr = mft_->ProcessInput(0, sample.Get(), 0);
  if (hr == MF_E_NOTACCEPTING) {
    // Output is pending; the caller drains and retries once.
    return false;
  }
  return SUCCEEDED(hr);
}

bool H264Decoder::upload_software(IMFMediaBuffer* buf, DecodedFrame& out) {
  // A 2D buffer knows its real row pitch; the media type's default stride can differ from it.
  ComPtr<IMF2DBuffer> two_d;
  BYTE* p = nullptr;
  std::size_t pitch = stride_;
  if (SUCCEEDED(buf->QueryInterface(__uuidof(IMF2DBuffer), two_d.PutVoid()))) {
    LONG real = 0;
    if (FAILED(two_d->Lock2D(&p, &real))) return false;
    if (real < width_) {
      two_d->Unlock2D();
      return false;
    }
    pitch = static_cast<std::size_t>(real);
  } else {
    DWORD max_len = 0, cur_len = 0;
    if (FAILED(buf->Lock(&p, &max_len, &cur_len))) return false;
    if (cur_len < pitch * coded_height_ + pitch * (coded_height_ / 2)) {
      buf->Unlock();
      return false;
    }
  }
  const std::size_t y_size = pitch * coded_height_;
  auto unlock = [&] {
    if (two_d) {
      two_d->Unlock2D();
    } else {
      buf->Unlock();
    }
  };
  sw_bgra_.resize(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4);
  nv12_to_bgra(p, static_cast<int>(pitch), p + y_size, static_cast<int>(pitch), width_, height_, sw_bgra_.data());
  unlock();

  D3D11_TEXTURE2D_DESC d{};
  if (sw_texture_) sw_texture_->GetDesc(&d);
  if (!sw_texture_ || static_cast<int>(d.Width) != width_ || static_cast<int>(d.Height) != height_) {
    d = {};
    d.Width = static_cast<UINT>(width_);
    d.Height = static_cast<UINT>(height_);
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, sw_texture_.Put()))) return false;
  }
  ComPtr<ID3D11DeviceContext> ctx;
  device_->GetImmediateContext(ctx.Put());
  ctx->UpdateSubresource(sw_texture_.Get(), 0, nullptr, sw_bgra_.data(),
                         static_cast<UINT>(width_) * 4, 0);
  out.texture = sw_texture_;
  out.subresource = 0;
  out.nv12 = false;
  return true;
}

H264Decoder::Result H264Decoder::get_output(DecodedFrame& out) {
  if (!mft_) return Result::Error;
  for (int attempt = 0; attempt < 3; ++attempt) {
    MFT_OUTPUT_DATA_BUFFER ob{};
    ComPtr<IMFSample> own;
    if (!provides_samples_) {
      MFT_OUTPUT_STREAM_INFO info{};
      mft_->GetOutputStreamInfo(0, &info);
      ComPtr<IMFMediaBuffer> mb;
      if (FAILED(MFCreateMemoryBuffer(info.cbSize ? info.cbSize : stride_ * coded_height_ * 3 / 2,
                                      mb.Put())) ||
          FAILED(MFCreateSample(own.Put()))) {
        return Result::Error;
      }
      own->AddBuffer(mb.Get());
      ob.pSample = own.Get();
    }
    DWORD status = 0;
    const HRESULT hr = mft_->ProcessOutput(0, 1, &ob, &status);
    if (ob.pEvents) ob.pEvents->Release();
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return Result::NeedMore;
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      if (!negotiate_output()) {
        error_ = L"decoder output format change failed";
        return Result::Error;
      }
      continue;
    }
    if (FAILED(hr)) {
      error_ = L"decoder error";
      return Result::Error;
    }

    ComPtr<IMFSample> sample;
    if (provides_samples_) {
      sample = ComPtr<IMFSample>();
      *sample.Put() = ob.pSample;  // takes the reference the MFT gave us
    } else {
      sample = own;
      if (ob.pSample && ob.pSample != own.Get()) ob.pSample->Release();
    }
    if (!sample) return Result::NeedMore;

    LONGLONG t = 0;
    sample->GetSampleTime(&t);
    out = DecodedFrame{};
    out.pts_us = t / 10;
    out.width = width_;
    out.height = height_;

    ComPtr<IMFMediaBuffer> mb;
    if (FAILED(sample->GetBufferByIndex(0, mb.Put()))) return Result::Error;
    ComPtr<IMFDXGIBuffer> dxgi;
    if (hardware_ && mb.As(&dxgi)) {
      ComPtr<ID3D11Texture2D> tex;
      UINT sub = 0;
      if (SUCCEEDED(dxgi->GetResource(__uuidof(ID3D11Texture2D), tex.PutVoid())) &&
          SUCCEEDED(dxgi->GetSubresourceIndex(&sub))) {
        out.texture = tex;
        out.subresource = sub;
        out.nv12 = true;
        out.keepalive = sample;
        return Result::Frame;
      }
      return Result::Error;
    }
    // Software MFT (or hardware MFT that returned system memory). With one buffer this is that buffer.
    ComPtr<IMFMediaBuffer> contiguous;
    if (FAILED(sample->ConvertToContiguousBuffer(contiguous.Put()))) return Result::Error;
    if (!upload_software(contiguous.Get(), out)) return Result::Error;
    return Result::Frame;
  }
  return Result::Error;
}

void H264Decoder::flush() {
  if (mft_) {
    mft_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
  }
}

}  // namespace phonecam
