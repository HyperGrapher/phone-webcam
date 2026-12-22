// SPDX-License-Identifier: MIT
#include "frame_converter.h"

#include <algorithm>

#include "phonecam/core/layout.h"

namespace phonecam {

bool FrameConverter::init(ID3D11Device* device, int out_w, int out_h) {
  device->AddRef();
  *device_.Put() = device;
  device_->GetImmediateContext(ctx_.Put());
  device_.As(&vdev_);
  ctx_.As(&vctx_);
  if (!vdev_ || !vctx_) return false;
  out_w_ = out_w;
  out_h_ = out_h;

  D3D11_TEXTURE2D_DESC d{};
  d.Width = static_cast<UINT>(out_w);
  d.Height = static_cast<UINT>(out_h);
  d.MipLevels = 1;
  d.ArraySize = 1;
  d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  d.SampleDesc.Count = 1;
  d.Usage = D3D11_USAGE_DEFAULT;
  d.BindFlags = D3D11_BIND_RENDER_TARGET;
  if (FAILED(device_->CreateTexture2D(&d, nullptr, target_.Put()))) return false;
  d.Usage = D3D11_USAGE_STAGING;
  d.BindFlags = 0;
  d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  for (auto& s : staging_) {
    if (FAILED(device_->CreateTexture2D(&d, nullptr, s.Put()))) return false;
  }
  bgr_.assign(static_cast<std::size_t>(out_w) * static_cast<std::size_t>(out_h) * 3, 0);
  return true;
}

bool FrameConverter::ensure_processor(const DecodedFrame& f) {
  if (vp_ && src_w_ == f.width && src_h_ == f.height) return true;
  views_.clear();
  vp_.Reset();
  venum_.Reset();
  out_view_.Reset();
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
  cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cd.InputWidth = static_cast<UINT>(f.width);
  cd.InputHeight = static_cast<UINT>(f.height);
  cd.OutputWidth = static_cast<UINT>(out_w_);
  cd.OutputHeight = static_cast<UINT>(out_h_);
  cd.InputFrameRate = {30, 1};
  cd.OutputFrameRate = {30, 1};
  cd.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
  if (FAILED(vdev_->CreateVideoProcessorEnumerator(&cd, venum_.Put()))) return false;
  if (FAILED(vdev_->CreateVideoProcessor(venum_.Get(), 0, vp_.Put()))) return false;
  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od{};
  od.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
  if (FAILED(vdev_->CreateVideoProcessorOutputView(target_.Get(), venum_.Get(), &od,
                                                   out_view_.Put()))) {
    return false;
  }
  src_w_ = f.width;
  src_h_ = f.height;
  return true;
}

ID3D11VideoProcessorInputView* FrameConverter::input_view(const DecodedFrame& f) {
  for (const auto& v : views_) {
    if (v.texture == f.texture.Get() && v.slice == f.subresource) return v.view.Get();
  }
  if (views_.size() >= 32) views_.clear();  // the surfaces were replaced: start over
  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC id{};
  id.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
  id.Texture2D.MipSlice = 0;
  id.Texture2D.ArraySlice = f.subresource;
  ComPtr<ID3D11VideoProcessorInputView> iv;
  if (FAILED(vdev_->CreateVideoProcessorInputView(f.texture.Get(), venum_.Get(), &id, iv.Put()))) {
    return nullptr;
  }
  views_.push_back(View{f.texture.Get(), f.subresource, iv});
  return views_.back().view.Get();
}

bool FrameConverter::submit(const DecodedFrame& f) {
  if (!f.texture || f.width <= 0 || f.height <= 0 || !ensure_processor(f)) return false;
  ID3D11VideoProcessorInputView* view = input_view(f);
  if (!view) return false;

  const Placement pl = place_frame(f.width, f.height, out_w_, out_h_, fill_);
  RECT src{pl.src.left, pl.src.top, pl.src.right, pl.src.bottom};
  RECT dst{pl.dst.left, pl.dst.top, pl.dst.right, pl.dst.bottom};
  RECT full{0, 0, out_w_, out_h_};
  vctx_->VideoProcessorSetStreamSourceRect(vp_.Get(), 0, TRUE, &src);
  vctx_->VideoProcessorSetStreamDestRect(vp_.Get(), 0, TRUE, &dst);
  vctx_->VideoProcessorSetOutputTargetRect(vp_.Get(), TRUE, &full);
  D3D11_VIDEO_COLOR black{};
  black.RGBA = {0.0f, 0.0f, 0.0f, 1.0f};
  vctx_->VideoProcessorSetOutputBackgroundColor(vp_.Get(), FALSE, &black);

  D3D11_VIDEO_PROCESSOR_COLOR_SPACE in_cs{};
  if (f.nv12) {
    in_cs.YCbCr_Matrix = f.height >= 720 ? 1 : 0;
    in_cs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
  }
  vctx_->VideoProcessorSetStreamColorSpace(vp_.Get(), 0, &in_cs);
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE out_cs{};
  vctx_->VideoProcessorSetOutputColorSpace(vp_.Get(), &out_cs);

  D3D11_VIDEO_PROCESSOR_STREAM stream{};
  stream.Enable = TRUE;
  stream.pInputSurface = view;
  if (FAILED(vctx_->VideoProcessorBlt(vp_.Get(), out_view_.Get(), 0, 1, &stream))) return false;

  if (in_flight_ == kStaging) {  // nobody collected: the oldest picture is overwritten
    oldest_ = (oldest_ + 1) % kStaging;
    --in_flight_;
  }
  ctx_->CopyResource(staging_[(oldest_ + in_flight_) % kStaging].Get(), target_.Get());
  ++in_flight_;
  ctx_->Flush();  // start the GPU now; collect() picks the result up a moment later
  return true;
}

const std::uint8_t* FrameConverter::collect() {
  const std::uint8_t* result = nullptr;
  while (in_flight_ > 0) {
    ID3D11Texture2D* staging = staging_[oldest_].Get();
    D3D11_MAPPED_SUBRESOURCE m{};
    const HRESULT hr = ctx_->Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) break;
    oldest_ = (oldest_ + 1) % kStaging;
    --in_flight_;
    if (FAILED(hr)) continue;
    copy_bgr(m);
    ctx_->Unmap(staging, 0);
    result = bgr_.data();
  }
  return result;
}

void FrameConverter::copy_bgr(const D3D11_MAPPED_SUBRESOURCE& m) {
  // BGRA -> tightly packed BGR, top-down (the camera filter flips and pads it for DirectShow).
  for (int y = 0; y < out_h_; ++y) {
    const std::uint8_t* s_row = static_cast<const std::uint8_t*>(m.pData) +
                                static_cast<std::size_t>(y) * m.RowPitch;
    std::uint8_t* d_row = bgr_.data() + static_cast<std::size_t>(y) * out_w_ * 3;
    for (int x = 0; x < out_w_; ++x) {
      d_row[0] = s_row[0];
      d_row[1] = s_row[1];
      d_row[2] = s_row[2];
      s_row += 4;
      d_row += 3;
    }
  }
}

}  // namespace phonecam
