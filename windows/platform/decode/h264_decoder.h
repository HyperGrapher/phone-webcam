// SPDX-License-Identifier: MIT
#pragma once
// H.264 decoding through the Media Foundation decoder MFT, low-latency mode.
// Preferred path: D3D11-aware (hardware decode) -> NV12 texture on our device.
// Fallback: software MFT -> CPU NV12 -> BGRA texture.
#include <d3d11.h>
#include <mfidl.h>
#include <mftransform.h>

#include <cstdint>
#include <vector>

#include "../common/com_ptr.h"

namespace phonecam {

struct DecodedFrame {
  ComPtr<ID3D11Texture2D> texture;
  UINT subresource = 0;          // array slice (hardware path)
  int width = 0, height = 0;     // visible size (excludes decoder padding)
  bool nv12 = true;              // false: BGRA (software path)
  std::int64_t pts_us = 0;
  ComPtr<IMFSample> keepalive;   // holds the decoder's texture until we are done with it
};

class H264Decoder {
 public:
  enum class Result { NeedMore, Frame, Error };

  /// device must have been created with VIDEO_SUPPORT and BGRA_SUPPORT.
  bool init(ID3D11Device* device);
  void shutdown();

  /// Feeds one Annex-B access unit. Returns false if the decoder rejected it.
  bool decode(const std::uint8_t* data, std::size_t n, std::int64_t pts_us);
  /// Pulls one decoded picture if available.
  Result get_output(DecodedFrame& out);
  void flush();

  bool hardware() const { return hardware_; }
  const wchar_t* error_text() const { return error_; }

 private:
  bool negotiate_output();
  bool upload_software(IMFMediaBuffer* buf, DecodedFrame& out);

  ComPtr<ID3D11Device> device_;
  ComPtr<IMFDXGIDeviceManager> manager_;
  ComPtr<IMFTransform> mft_;
  bool hardware_ = false;
  bool provides_samples_ = false;
  int width_ = 0, height_ = 0;       // visible size
  UINT stride_ = 0;                  // software path, bytes
  UINT coded_height_ = 0;
  ComPtr<ID3D11Texture2D> sw_texture_;
  std::vector<std::uint8_t> sw_bgra_;
  const wchar_t* error_ = L"";
};

}  // namespace phonecam
