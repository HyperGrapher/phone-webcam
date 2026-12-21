// SPDX-License-Identifier: MIT
#pragma once
// Pure pixel helpers for the virtual camera: composing a top-down BGR24 source into a DirectShow
// DIB (bottom-up, rows padded to 4 bytes) with letterboxing, and the built-in "no source"
// picture. No Windows or GDI dependency, so the camera filter works in sandboxed processes and
// the code is unit tested on Linux.
#include <cstddef>
#include <cstdint>

namespace phonecam {

inline std::size_t dib_stride(int width) {
  return (static_cast<std::size_t>(width) * 3 + 3) & ~static_cast<std::size_t>(3);
}
inline std::size_t dib_size(int width, int height) {
  return dib_stride(width) * static_cast<std::size_t>(height);
}

/// Writes src (top-down, tightly packed BGR24, sw x sh) into dib (bottom-up, dib_stride rows,
/// dw x dh). Same size: straight flipped copy. Different size: fit inside while keeping the
/// aspect ratio (nearest neighbour), black bars around it.
/// top_down: the DIB was negotiated with a negative height, so rows are not flipped.
void compose_dib(const std::uint8_t* src, int sw, int sh, std::uint8_t* dib, int dw, int dh,
                 bool top_down = false);

/// Draws the "PhoneCam / NO SOURCE" picture into a top-down tightly packed BGR24 buffer.
void render_no_source(std::uint8_t* bgr_top_down, int w, int h);

}  // namespace phonecam
