// SPDX-License-Identifier: MIT
#pragma once
// CPU NV12 -> BGRA conversion, used only by the software-decode fallback.
// Limited-range BT.709 for height >= 720, BT.601 below (the usual convention).
#include <cstddef>
#include <cstdint>

namespace phonecam {

/// y_stride and uv_stride are in bytes; uv plane is interleaved CbCr at half resolution.
/// dst is tightly packed width*4 bytes per row, alpha = 255.
void nv12_to_bgra(const std::uint8_t* y, std::size_t y_stride, const std::uint8_t* uv,
                  std::size_t uv_stride, int width, int height, std::uint8_t* dst);

}  // namespace phonecam
