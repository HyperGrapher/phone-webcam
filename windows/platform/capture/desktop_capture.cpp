// SPDX-License-Identifier: MIT
#include "desktop_capture.h"

#include <windows.h>

#include <cwchar>

namespace phonecam {

bool DesktopCapture::open(ID3D11Device* device, int output_index, IRect region, bool cursor) {
  device->AddRef();
  *device_.Put() = device;
  device_->GetImmediateContext(ctx_.Put());
  output_ = output_index;
  region_ = region;
  cursor_ = cursor;
  return create_duplication() && ensure_textures();
}

bool DesktopCapture::create_duplication() {
  dup_.Reset();
  ComPtr<IDXGIDevice> dxgi;
  ComPtr<IDXGIAdapter> adapter;
  ComPtr<IDXGIOutput> output;
  if (!device_.As(&dxgi) || FAILED(dxgi->GetAdapter(adapter.Put()))) {
    error_ = L"cannot reach the graphics adapter";
    return false;
  }
  if (adapter->EnumOutputs(static_cast<UINT>(output_), output.Put()) == DXGI_ERROR_NOT_FOUND) {
    error_ = L"that monitor is attached to another graphics card, which PhoneCam cannot capture yet";
    return false;
  }
  DXGI_OUTPUT_DESC d{};
  output->GetDesc(&d);
  monitor_rect_ = {d.DesktopCoordinates.left, d.DesktopCoordinates.top, d.DesktopCoordinates.right, d.DesktopCoordinates.bottom};
  mon_w_ = monitor_rect_.width();
  mon_h_ = monitor_rect_.height();

  // Effective area: the requested region clipped to the monitor, or all of it.
  area_ = {0, 0, mon_w_, mon_h_};
  if (region_.width() > 0 && region_.height() > 0) {
    area_.left = (std::max)(0, region_.left & ~1);
    area_.top = (std::max)(0, region_.top & ~1);
    area_.right = (std::min)(mon_w_, area_.left + ((region_.width()) & ~1));
    area_.bottom = (std::min)(mon_h_, area_.top + ((region_.height()) & ~1));
    if (area_.width() < 16 || area_.height() < 16) area_ = {0, 0, mon_w_, mon_h_};
  }
  screen_rect_ = {monitor_rect_.left + area_.left, monitor_rect_.top + area_.top, monitor_rect_.left + area_.right,
                  monitor_rect_.top + area_.bottom};

  ComPtr<IDXGIOutput1> output1;
  if (!output.As(&output1)) {
    error_ = L"Desktop Duplication needs Windows 8 or newer";
    return false;
  }
  const HRESULT hr = output1->DuplicateOutput(device_.Get(), dup_.Put());
  if (FAILED(hr)) {
    // E_ACCESSDENIED: secure desktop (UAC prompt, lock screen). DXGI_ERROR_NOT_CURRENTLY_AVAILABLE: too many duplications.
    error_ = hr == E_ACCESSDENIED ? L"the screen is protected right now (lock screen or administrator prompt)"
                                  : L"cannot capture this monitor";
    return false;
  }
  DXGI_OUTDUPL_DESC od{};
  dup_->GetDesc(&od);
  switch (od.Rotation) {
    case DXGI_MODE_ROTATION_ROTATE90: rotation_ = 90; break;
    case DXGI_MODE_ROTATION_ROTATE180: rotation_ = 180; break;
    case DXGI_MODE_ROTATION_ROTATE270: rotation_ = 270; break;
    default: rotation_ = 0; break;
  }
  return true;
}

bool DesktopCapture::ensure_textures() {
  const int w = area_.width(), h = area_.height();
  if (w <= 0 || h <= 0) return false;
  D3D11_TEXTURE2D_DESC d{};
  if (work_) work_->GetDesc(&d);
  if (work_ && set_up_rotation_ == rotation_ && static_cast<int>(d.Width) == w && static_cast<int>(d.Height) == h) return true;
  desktop_.Reset();
  work_.Reset();
  have_image_ = false;
  const bool sideways = rotation_ == 90 || rotation_ == 270;
  const int pw = sideways ? h : w, ph = sideways ? w : h;
  D3D11_TEXTURE2D_DESC t{};
  t.Width = static_cast<UINT>(pw);
  t.Height = static_cast<UINT>(ph);
  t.MipLevels = 1;
  t.ArraySize = 1;
  t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  t.SampleDesc.Count = 1;
  t.Usage = D3D11_USAGE_DEFAULT;
  t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  if (FAILED(device_->CreateTexture2D(&t, nullptr, desktop_.Put()))) return false;
  t.Width = static_cast<UINT>(w);
  t.Height = static_cast<UINT>(h);
  t.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
  if (FAILED(device_->CreateTexture2D(&t, nullptr, work_.Put()))) return false;
  set_up_rotation_ = rotation_;
  in_view_.Reset();
  out_view_.Reset();
  vp_.Reset();
  venum_.Reset();
  if (rotation_ != 0 && !setup_rotation(pw, ph)) {
    error_ = L"this graphics card cannot capture a rotated monitor";
    work_.Reset();
    return false;
  }
  return true;
}

bool DesktopCapture::setup_rotation(int panel_w, int panel_h) {
  ComPtr<ID3D11VideoDevice> vdev;
  if (!device_.As(&vdev) || !ctx_.As(&vctx_)) return false;
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
  cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cd.InputWidth = static_cast<UINT>(panel_w);
  cd.InputHeight = static_cast<UINT>(panel_h);
  cd.OutputWidth = static_cast<UINT>(area_.width());
  cd.OutputHeight = static_cast<UINT>(area_.height());
  cd.InputFrameRate = {30, 1};
  cd.OutputFrameRate = {30, 1};
  cd.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
  if (FAILED(vdev->CreateVideoProcessorEnumerator(&cd, venum_.Put()))) return false;
  D3D11_VIDEO_PROCESSOR_CAPS caps{};
  if (FAILED(venum_->GetVideoProcessorCaps(&caps)) || !(caps.FeatureCaps & D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_ROTATION)) return false;
  if (FAILED(vdev->CreateVideoProcessor(venum_.Get(), 0, vp_.Put()))) return false;
  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC id{};
  id.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
  if (FAILED(vdev->CreateVideoProcessorInputView(desktop_.Get(), venum_.Get(), &id, in_view_.Put()))) return false;
  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od{};
  od.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
  return SUCCEEDED(vdev->CreateVideoProcessorOutputView(work_.Get(), venum_.Get(), &od, out_view_.Put()));
}

bool DesktopCapture::draw_upright() {
  const auto turn = rotation_ == 90 ? D3D11_VIDEO_PROCESSOR_ROTATION_90
                    : rotation_ == 180 ? D3D11_VIDEO_PROCESSOR_ROTATION_180
                                       : D3D11_VIDEO_PROCESSOR_ROTATION_270;
  vctx_->VideoProcessorSetStreamRotation(vp_.Get(), 0, TRUE, turn);
  D3D11_VIDEO_PROCESSOR_STREAM stream{};
  stream.Enable = TRUE;
  stream.pInputSurface = in_view_.Get();
  return SUCCEEDED(vctx_->VideoProcessorBlt(vp_.Get(), out_view_.Get(), 0, 1, &stream));
}

bool DesktopCapture::grab(DecodedFrame& out) {
  if (!dup_ || !work_) {  // lost earlier (resolution change, lock screen): try again each tick
    if (!create_duplication() || !ensure_textures()) return false;
  }

  // Take the newest desktop image if one is ready (does not wait).
  DXGI_OUTDUPL_FRAME_INFO info{};
  ComPtr<IDXGIResource> res;
  const HRESULT hr = dup_->AcquireNextFrame(0, &info, res.Put());
  if (hr == DXGI_ERROR_ACCESS_LOST) {
    dup_.Reset();
    return false;
  }
  if (FAILED(hr) && hr != DXGI_ERROR_WAIT_TIMEOUT) {  // tell the user, and start over next time
    wchar_t text[64];
    swprintf_s(text, L"cannot capture this monitor (0x%08X)", static_cast<unsigned>(hr));
    error_ = text;
    dup_.Reset();
    return false;
  }
  error_.clear();
  if (SUCCEEDED(hr)) {
    if (info.LastPresentTime.QuadPart != 0) {
      ComPtr<ID3D11Texture2D> tex;
      if (res.As(&tex)) {
        const IRect p = to_panel(area_, mon_w_, mon_h_, rotation_);
        D3D11_BOX box{static_cast<UINT>(p.left), static_cast<UINT>(p.top), 0,
                      static_cast<UINT>(p.right), static_cast<UINT>(p.bottom), 1};
        ctx_->CopySubresourceRegion(desktop_.Get(), 0, 0, 0, 0, tex.Get(), 0, &box);
        have_image_ = true;
      }
    }
    dup_->ReleaseFrame();
  }
  if (!have_image_) return false;

  if (rotation_ == 0) {
    ctx_->CopyResource(work_.Get(), desktop_.Get());
  } else if (!draw_upright()) {
    error_ = L"cannot turn the picture of this rotated monitor";
    return false;
  }
  if (cursor_) {
    CURSORINFO ci{sizeof(ci)};
    ICONINFO ii{};
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor && GetIconInfo(ci.hCursor, &ii)) {
      const int x = ci.ptScreenPos.x - screen_rect_.left - static_cast<int>(ii.xHotspot);
      const int y = ci.ptScreenPos.y - screen_rect_.top - static_cast<int>(ii.yHotspot);
      if (ii.hbmMask) DeleteObject(ii.hbmMask);
      if (ii.hbmColor) DeleteObject(ii.hbmColor);
      ComPtr<IDXGISurface1> surf;
      if (work_.As(&surf)) {
        HDC dc = nullptr;
        if (SUCCEEDED(surf->GetDC(FALSE, &dc))) {
          DrawIconEx(dc, x, y, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
          surf->ReleaseDC(nullptr);
        }
      }
    }
  }

  out.texture = work_;
  out.subresource = 0;
  out.width = area_.width();
  out.height = area_.height();
  out.nv12 = false;
  out.pts_us = 0;
  out.keepalive.Reset();
  return true;
}

}  // namespace phonecam
