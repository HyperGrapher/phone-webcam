// SPDX-License-Identifier: MIT
#pragma once
// Decoded picture (NV12 or BGRA texture) -> top-down BGR24 in system memory, scaled to a fixed
// output size with letterboxing. The video processor does the scale and colour conversion on the
// GPU; a staging texture reads the result back (architecture 5.2).
#include <d3d11.h>

#include <cstdint>
#include <vector>

#include "../common/com_ptr.h"
#include "../decode/h264_decoder.h"

namespace phonecam {

class FrameConverter {
 public:
  bool init(ID3D11Device* device, int out_w, int out_h);
  /// Returns a pointer to out_w*out_h*3 bytes (valid until the next call), or nullptr on failure.
  const std::uint8_t* convert(const DecodedFrame& f);
  /// false: whole picture with black bars; true: cover the output, cropping the picture's edges.
  void set_fill(bool fill) { fill_ = fill; }
  int width() const { return out_w_; }
  int height() const { return out_h_; }

 private:
  bool ensure_processor(const DecodedFrame& f);

  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<ID3D11VideoDevice> vdev_;
  ComPtr<ID3D11VideoContext> vctx_;
  ComPtr<ID3D11VideoProcessorEnumerator> venum_;
  ComPtr<ID3D11VideoProcessor> vp_;
  ComPtr<ID3D11Texture2D> target_;
  ComPtr<ID3D11VideoProcessorOutputView> out_view_;
  ComPtr<ID3D11Texture2D> staging_;
  int out_w_ = 0, out_h_ = 0;
  int src_w_ = 0, src_h_ = 0;
  bool fill_ = false;
  std::vector<std::uint8_t> bgr_;
};

}  // namespace phonecam
