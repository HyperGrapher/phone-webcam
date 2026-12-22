// SPDX-License-Identifier: MIT
#include "preview_renderer.h"

#include <algorithm>

namespace phonecam {

bool PreviewRenderer::init(HWND hwnd, ID3D11Device* device) {
  hwnd_ = hwnd;
  device->AddRef();
  *device_.Put() = device;
  device_->GetImmediateContext(ctx_.Put());
  device_.As(&vdev_);
  ctx_.As(&vctx_);
  if (!vdev_ || !vctx_) return false;

  ComPtr<IDXGIDevice1> dxgi_dev;
  ComPtr<IDXGIAdapter> adapter;
  ComPtr<IDXGIFactory2> factory;
  if (!device_.As(&dxgi_dev) || FAILED(dxgi_dev->GetAdapter(adapter.Put())) ||
      FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), factory.PutVoid()))) {
    return false;
  }
  dxgi_dev->SetMaximumFrameLatency(1);

  RECT rc;
  GetClientRect(hwnd, &rc);
  width_ = std::max<LONG>(rc.right, 1);
  height_ = std::max<LONG>(rc.bottom, 1);

  DXGI_SWAP_CHAIN_DESC1 sd{};
  sd.Width = width_;
  sd.Height = height_;
  sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.BufferCount = 2;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  if (FAILED(factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &sd, nullptr, nullptr,
                                             swap_.Put()))) {
    return false;
  }
  factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.Put()))) return false;
  if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(dwrite_.Put())))) {
    return false;
  }
  return true;
}

void PreviewRenderer::resize(UINT w, UINT h) {
  w = std::max<UINT>(w, 1);
  h = std::max<UINT>(h, 1);
  if (!swap_ || (w == width_ && h == height_)) return;
  width_ = w;
  height_ = h;
  bg_brush_.Reset();
  fg_brush_.Reset();
  rt_.Reset();  // ResizeBuffers fails while anything still holds a buffer
  swap_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
  vp_.Reset();
  venum_.Reset();
}

bool PreviewRenderer::ensure_processor(const DecodedFrame& f) {
  if (vp_ && vp_src_w_ == f.width && vp_src_h_ == f.height && vp_dst_w_ == width_ &&
      vp_dst_h_ == height_) {
    return true;
  }
  vp_.Reset();
  venum_.Reset();
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
  cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cd.InputWidth = static_cast<UINT>(f.width);
  cd.InputHeight = static_cast<UINT>(f.height);
  cd.OutputWidth = width_;
  cd.OutputHeight = height_;
  cd.InputFrameRate = {30, 1};
  cd.OutputFrameRate = {30, 1};
  cd.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
  if (FAILED(vdev_->CreateVideoProcessorEnumerator(&cd, venum_.Put()))) return false;
  if (FAILED(vdev_->CreateVideoProcessor(venum_.Get(), 0, vp_.Put()))) return false;
  vp_src_w_ = f.width;
  vp_src_h_ = f.height;
  vp_dst_w_ = width_;
  vp_dst_h_ = height_;
  return true;
}

bool PreviewRenderer::blit(const DecodedFrame& f) {
  if (!f.texture || f.width <= 0 || f.height <= 0 || !ensure_processor(f)) return false;

  ComPtr<ID3D11Texture2D> back;
  if (FAILED(swap_->GetBuffer(0, __uuidof(ID3D11Texture2D), back.PutVoid()))) return false;

  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od{};
  od.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
  ComPtr<ID3D11VideoProcessorOutputView> ov;
  if (FAILED(vdev_->CreateVideoProcessorOutputView(back.Get(), venum_.Get(), &od, ov.Put()))) {
    return false;
  }
  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC id{};
  id.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
  id.Texture2D.MipSlice = 0;
  id.Texture2D.ArraySlice = f.subresource;
  ComPtr<ID3D11VideoProcessorInputView> iv;
  if (FAILED(vdev_->CreateVideoProcessorInputView(f.texture.Get(), venum_.Get(), &id, iv.Put()))) {
    return false;
  }

  // Letterbox: keep the picture's aspect ratio inside the window.
  const double sx = static_cast<double>(width_) / f.width;
  const double sy = static_cast<double>(height_) / f.height;
  const double s = std::min(sx, sy);
  const LONG dw = static_cast<LONG>(f.width * s);
  const LONG dh = static_cast<LONG>(f.height * s);
  RECT src{0, 0, f.width, f.height};
  RECT dst{static_cast<LONG>((width_ - dw) / 2), static_cast<LONG>((height_ - dh) / 2), 0, 0};
  dst.right = dst.left + dw;
  dst.bottom = dst.top + dh;
  RECT full{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};

  vctx_->VideoProcessorSetStreamSourceRect(vp_.Get(), 0, TRUE, &src);
  vctx_->VideoProcessorSetStreamDestRect(vp_.Get(), 0, TRUE, &dst);
  vctx_->VideoProcessorSetOutputTargetRect(vp_.Get(), TRUE, &full);
  D3D11_VIDEO_COLOR bg{};
  bg.RGBA = {0.082f, 0.090f, 0.102f, 1.0f};  // #15171a
  vctx_->VideoProcessorSetOutputBackgroundColor(vp_.Get(), FALSE, &bg);

  D3D11_VIDEO_PROCESSOR_COLOR_SPACE in_cs{};
  if (f.nv12) {
    in_cs.YCbCr_Matrix = f.height >= 720 ? 1 : 0;  // BT.709 / BT.601
    in_cs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
  } else {
    in_cs.RGB_Range = 0;  // full range
  }
  vctx_->VideoProcessorSetStreamColorSpace(vp_.Get(), 0, &in_cs);
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE out_cs{};
  out_cs.RGB_Range = 0;
  vctx_->VideoProcessorSetOutputColorSpace(vp_.Get(), &out_cs);

  D3D11_VIDEO_PROCESSOR_STREAM stream{};
  stream.Enable = TRUE;
  stream.pInputSurface = iv.Get();
  return SUCCEEDED(vctx_->VideoProcessorBlt(vp_.Get(), ov.Get(), 0, 1, &stream));
}

void PreviewRenderer::draw_overlay(const std::wstring& text) {
  if (!rt_) {
    // With a flip-model swap chain, buffer 0 always stands for the current back buffer.
    ComPtr<IDXGISurface> surf;
    if (FAILED(swap_->GetBuffer(0, __uuidof(IDXGISurface), surf.PutVoid()))) return;
    D2D1_RENDER_TARGET_PROPERTIES props{};
    props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    props.pixelFormat = {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED};
    props.dpiX = props.dpiY = 96.0f;
    if (FAILED(d2d_->CreateDxgiSurfaceRenderTarget(surf.Get(), &props, rt_.Put()))) return;
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x1e2125, 0.82f), bg_brush_.Put());
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xe8eaed), fg_brush_.Put());
  }
  if (!bg_brush_ || !fg_brush_) return;

  const float scale = std::max(1.0f, static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f);
  if (!format_ || format_dpi_ != scale) {
    format_.Reset();
    dwrite_->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f * scale,
                              L"", format_.Put());
    format_dpi_ = scale;
    if (!format_) return;
  }
  const float pad = 8.0f * scale;
  ComPtr<IDWriteTextLayout> layout;
  if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format_.Get(),
                                       static_cast<float>(width_) - 2 * pad,
                                       static_cast<float>(height_) - 2 * pad, layout.Put()))) {
    return;
  }
  DWRITE_TEXT_METRICS m{};
  layout->GetMetrics(&m);

  rt_->BeginDraw();
  rt_->FillRectangle(D2D1::RectF(pad / 2, pad / 2, pad * 1.5f + m.width, pad * 1.5f + m.height), bg_brush_.Get());
  rt_->DrawTextLayout(D2D1::Point2F(pad, pad), layout.Get(), fg_brush_.Get());
  if (FAILED(rt_->EndDraw())) {  // recreate on the next picture
    bg_brush_.Reset();
    fg_brush_.Reset();
    rt_.Reset();
  }
}

bool PreviewRenderer::present(const DecodedFrame* frame, const std::wstring& overlay) {
  if (!swap_) return false;
  bool drew = false;
  if (frame) drew = blit(*frame);
  if (!drew) {
    // No picture: clear to the background colour.
    ComPtr<ID3D11Texture2D> back;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (SUCCEEDED(swap_->GetBuffer(0, __uuidof(ID3D11Texture2D), back.PutVoid())) &&
        SUCCEEDED(device_->CreateRenderTargetView(back.Get(), nullptr, rtv.Put()))) {
      const float c[4] = {0.082f, 0.090f, 0.102f, 1.0f};
      ctx_->ClearRenderTargetView(rtv.Get(), c);
    }
  }
  draw_overlay(overlay);
  const HRESULT hr = swap_->Present(0, 0);
  return hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET;
}

}  // namespace phonecam
