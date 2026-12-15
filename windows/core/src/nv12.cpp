// SPDX-License-Identifier: MIT
#include "phonecam/core/nv12.h"

#include <algorithm>

namespace phonecam {
namespace {
inline std::uint8_t clamp8(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }
}  // namespace

void nv12_to_bgra(const std::uint8_t* y, std::size_t y_stride, const std::uint8_t* uv,
                  std::size_t uv_stride, int width, int height, std::uint8_t* dst) {
  // Fixed-point (x256) coefficients.
  const bool hd = height >= 720;
  const int cr_r = hd ? 459 : 409;   // 1.793 / 1.596
  const int cb_g = hd ? 55 : 100;    // 0.213 / 0.391
  const int cr_g = hd ? 136 : 208;   // 0.533 / 0.813
  const int cb_b = hd ? 541 : 516;   // 2.112 / 2.018
  for (int row = 0; row < height; ++row) {
    const std::uint8_t* yr = y + static_cast<std::size_t>(row) * y_stride;
    const std::uint8_t* uvr = uv + static_cast<std::size_t>(row / 2) * uv_stride;
    std::uint8_t* out = dst + static_cast<std::size_t>(row) * static_cast<std::size_t>(width) * 4;
    for (int col = 0; col < width; ++col) {
      const int c = (static_cast<int>(yr[col]) - 16) * 298;
      const int d = static_cast<int>(uvr[(col / 2) * 2]) - 128;
      const int e = static_cast<int>(uvr[(col / 2) * 2 + 1]) - 128;
      out[0] = clamp8((c + cb_b * d + 128) >> 8);
      out[1] = clamp8((c - cb_g * d - cr_g * e + 128) >> 8);
      out[2] = clamp8((c + cr_r * e + 128) >> 8);
      out[3] = 255;
      out += 4;
    }
  }
}

}  // namespace phonecam
