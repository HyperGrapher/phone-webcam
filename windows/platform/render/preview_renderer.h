// SPDX-License-Identifier: MIT
#pragma once
// D3D11 flip-model swap chain: the video processor scales/converts the decoded picture into the
// back buffer (letterboxed), then Direct2D/DirectWrite draws the stats overlay on top.
#include <d2d1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <windows.h>

#include <string>

#include "../common/com_ptr.h"
#include "../decode/h264_decoder.h"

namespace phonecam {

class PreviewRenderer {
 public:
  bool init(HWND hwnd, ID3D11Device* device);
  void resize(UINT w, UINT h);
  /// frame may be null (nothing decoded yet): draws only the background and the overlay.
  /// Returns false on a fatal device error.
  bool present(const DecodedFrame* frame, const std::wstring& overlay);

 private:
  bool create_target();
  bool ensure_processor(const DecodedFrame& f);
  bool blit(const DecodedFrame& f);
  void draw_overlay(const std::wstring& text);

  HWND hwnd_ = nullptr;
  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<ID3D11VideoDevice> vdev_;
  ComPtr<ID3D11VideoContext> vctx_;
  ComPtr<IDXGISwapChain1> swap_;
  ComPtr<ID2D1Factory> d2d_;
  ComPtr<IDWriteFactory> dwrite_;
  ComPtr<IDWriteTextFormat> format_;
  float format_dpi_ = 0;
  // Direct2D target on the swap chain's buffer, made once; released before the buffers are resized.
  ComPtr<ID2D1RenderTarget> rt_;
  ComPtr<ID2D1SolidColorBrush> bg_brush_, fg_brush_;

  ComPtr<ID3D11VideoProcessorEnumerator> venum_;
  ComPtr<ID3D11VideoProcessor> vp_;
  int vp_src_w_ = 0, vp_src_h_ = 0;
  UINT vp_dst_w_ = 0, vp_dst_h_ = 0;
  UINT width_ = 0, height_ = 0;
};

}  // namespace phonecam
