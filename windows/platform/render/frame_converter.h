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
  /// Starts converting a picture on the GPU without waiting for it. False on failure.
  bool submit(const DecodedFrame& f);
  /// The newest finished picture not yet returned, out_w*out_h*3 bytes (valid until the next call), or
  /// nullptr when none is ready. Never waits for the GPU.
  const std::uint8_t* collect();
  bool pending() const { return in_flight_ > 0; }
  /// Forget pictures still in flight (the source changed).
  void discard() { in_flight_ = 0; }
  /// false: whole picture with black bars; true: cover the output, cropping the picture's edges.
  void set_fill(bool fill) { fill_ = fill; }
  int width() const { return out_w_; }
  int height() const { return out_h_; }

 private:
  bool ensure_processor(const DecodedFrame& f);
  ID3D11VideoProcessorInputView* input_view(const DecodedFrame& f);
  void copy_bgr(const D3D11_MAPPED_SUBRESOURCE& m);

  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<ID3D11VideoDevice> vdev_;
  ComPtr<ID3D11VideoContext> vctx_;
  ComPtr<ID3D11VideoProcessorEnumerator> venum_;
  ComPtr<ID3D11VideoProcessor> vp_;
  ComPtr<ID3D11Texture2D> target_;
  ComPtr<ID3D11VideoProcessorOutputView> out_view_;
  static constexpr int kStaging = 3;
  ComPtr<ID3D11Texture2D> staging_[kStaging];  // a ring: oldest_ .. oldest_ + in_flight_ - 1 are busy
  int oldest_ = 0, in_flight_ = 0;
  struct View {
    ID3D11Texture2D* texture;
    UINT slice;
    ComPtr<ID3D11VideoProcessorInputView> view;  // holds the texture, so the pointer stays unique
  };
  std::vector<View> views_;  // one per decoder surface
  int out_w_ = 0, out_h_ = 0;
  int src_w_ = 0, src_h_ = 0;
  bool fill_ = false;
  std::vector<std::uint8_t> bgr_;
};

}  // namespace phonecam
