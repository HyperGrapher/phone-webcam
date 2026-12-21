// SPDX-License-Identifier: MIT
#include "window_capture.h"

#include <windows.h>

#include <algorithm>

#include <dxgi.h>
#include <inspectable.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace phonecam {

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;
namespace wgd3d = winrt::Windows::Graphics::DirectX::Direct3D11;

struct WindowCapture::Impl {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> ctx;
  wgd3d::IDirect3DDevice d3d{nullptr};
  wgc::GraphicsCaptureItem item{nullptr};
  wgc::Direct3D11CaptureFramePool pool{nullptr};
  wgc::GraphicsCaptureSession session{nullptr};
  winrt::Windows::Graphics::SizeInt32 pool_size{};
  ComPtr<ID3D11Texture2D> image;  // our copy of the latest window picture
  int w = 0, h = 0;
  bool have_image = false;
};

WindowCapture::WindowCapture() : impl_(std::make_unique<Impl>()) {}

WindowCapture::~WindowCapture() {
  try {
    if (impl_->session) impl_->session.Close();
    if (impl_->pool) impl_->pool.Close();
  } catch (...) {
  }
}

bool WindowCapture::supported() {
  try {
    return wgc::GraphicsCaptureSession::IsSupported();
  } catch (...) {
    return false;
  }
}

bool WindowCapture::open(ID3D11Device* device, HWND window, bool cursor) {
  try {
    if (!supported()) {
      error_ = L"window capture needs Windows 10 version 1803 or newer";
      return false;
    }
    device->AddRef();
    *impl_->device.Put() = device;
    device->GetImmediateContext(impl_->ctx.Put());

    winrt::com_ptr<IDXGIDevice> dxgi;
    winrt::check_hresult(device->QueryInterface(IID_PPV_ARGS(dxgi.put())));
    winrt::com_ptr<::IInspectable> inspectable;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
    impl_->d3d = inspectable.as<wgd3d::IDirect3DDevice>();

    auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    winrt::check_hresult(interop->CreateForWindow(window, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                  winrt::put_abi(impl_->item)));
    impl_->pool_size = impl_->item.Size();
    impl_->pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
        impl_->d3d, wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, impl_->pool_size);
    impl_->session = impl_->pool.CreateCaptureSession(impl_->item);
    try {
      impl_->session.IsCursorCaptureEnabled(cursor);  // Windows 10 2004 and newer
    } catch (...) {
    }
    try {
      impl_->session.IsBorderRequired(false);  // Windows 11 only
    } catch (...) {
    }
    impl_->session.StartCapture();
    return true;
  } catch (const winrt::hresult_error&) {
    error_ = L"cannot capture that window (it may be protected or have closed)";
  } catch (...) {
    error_ = L"cannot capture that window";
  }
  return false;
}

bool WindowCapture::grab(DecodedFrame& out) {
  try {
    if (!impl_->pool) return false;
    // Take the newest picture; older ones are dropped.
    wgc::Direct3D11CaptureFrame frame{nullptr};
    while (auto next = impl_->pool.TryGetNextFrame()) frame = next;
    if (frame) {
      const auto size = frame.ContentSize();
      auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
      winrt::com_ptr<ID3D11Texture2D> tex;
      winrt::check_hresult(access->GetInterface(winrt::guid_of<ID3D11Texture2D>(), tex.put_void()));

      // Just after a resize the surface still has its old size: never copy from outside it.
      D3D11_TEXTURE2D_DESC surface{};
      tex->GetDesc(&surface);
      const int w = (std::min)(size.Width, static_cast<int>(surface.Width)) & ~1;
      const int h = (std::min)(size.Height, static_cast<int>(surface.Height)) & ~1;
      if (w >= 16 && h >= 16) {
        if (!impl_->image || impl_->w != w || impl_->h != h) {
          impl_->image.Reset();
          D3D11_TEXTURE2D_DESC t{};
          t.Width = static_cast<UINT>(w);
          t.Height = static_cast<UINT>(h);
          t.MipLevels = 1;
          t.ArraySize = 1;
          t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
          t.SampleDesc.Count = 1;
          t.Usage = D3D11_USAGE_DEFAULT;
          t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
          if (FAILED(impl_->device->CreateTexture2D(&t, nullptr, impl_->image.Put()))) return false;
          impl_->w = w;
          impl_->h = h;
        }
        D3D11_BOX box{0, 0, 0, static_cast<UINT>(w), static_cast<UINT>(h), 1};
        impl_->ctx->CopySubresourceRegion(impl_->image.Get(), 0, 0, 0, 0, tex.get(), 0, &box);
        impl_->have_image = true;
      }
      // The window was resized: the pool must follow or Windows scales the picture.
      if (size.Width != impl_->pool_size.Width || size.Height != impl_->pool_size.Height) {
        impl_->pool_size = size;
        impl_->pool.Recreate(impl_->d3d, wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
      }
    }
    if (!impl_->have_image) return false;
    out.texture = impl_->image;
    out.subresource = 0;
    out.width = impl_->w;
    out.height = impl_->h;
    out.nv12 = false;
    out.pts_us = 0;
    out.keepalive.Reset();
    return true;
  } catch (...) {
    error_ = L"the window can no longer be captured";
    return false;
  }
}

}  // namespace phonecam
