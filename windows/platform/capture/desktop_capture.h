// SPDX-License-Identifier: MIT
#pragma once
// Monitor / region capture with DXGI Desktop Duplication, plus the mouse cursor. One instance per
// source; call grab() at the desktop frame rate from the thread that owns the D3D device.
#include <d3d11.h>
#include <dxgi1_2.h>

#include <string>

#include "../common/com_ptr.h"
#include "../decode/h264_decoder.h"
#include "phonecam/core/layout.h"

namespace phonecam {

class DesktopCapture {
 public:
  /// output_index: DXGI output on the adapter that owns `device`. region: part of the monitor to send
  /// (empty rect = whole monitor), relative to the monitor.
  bool open(ID3D11Device* device, int output_index, IRect region, bool cursor);
  /// Produces the current picture (the last desktop image with the cursor drawn on it). Returns false
  /// if there is nothing to show yet or the duplication is being re-created.
  bool grab(DecodedFrame& out);
  const std::wstring& error() const { return error_; }
  /// Top-left of the captured area in virtual-desktop pixels (for the cursor and the live indicator).
  IRect screen_rect() const { return screen_rect_; }

 private:
  bool create_duplication();
  bool ensure_textures();
  bool setup_rotation(int panel_w, int panel_h);
  bool draw_upright();  // desktop_ (panel orientation) -> work_ (as the user sees it)

  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<IDXGIOutputDuplication> dup_;
  ComPtr<ID3D11Texture2D> desktop_;  // latest desktop image of the captured area, panel orientation
  ComPtr<ID3D11Texture2D> work_;     // desktop_ plus cursor, GDI compatible; handed out
  // Only for rotated monitors.
  ComPtr<ID3D11VideoContext> vctx_;
  ComPtr<ID3D11VideoProcessorEnumerator> venum_;
  ComPtr<ID3D11VideoProcessor> vp_;
  ComPtr<ID3D11VideoProcessorInputView> in_view_;
  ComPtr<ID3D11VideoProcessorOutputView> out_view_;
  int rotation_ = 0;       // clockwise degrees from the panel picture to the desktop
  int set_up_rotation_ = 0;  // rotation the textures were made for
  int output_ = 0;
  IRect region_;        // requested, monitor-relative; empty = all
  IRect area_;          // effective area inside the monitor
  IRect monitor_rect_;  // monitor in virtual-desktop pixels
  IRect screen_rect_;
  int mon_w_ = 0, mon_h_ = 0;
  bool cursor_ = true;
  bool have_image_ = false;
  std::wstring error_;
};

}  // namespace phonecam
