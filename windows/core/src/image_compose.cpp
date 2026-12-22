// SPDX-License-Identifier: MIT
#include "phonecam/core/image_compose.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace phonecam {

void compose_dib(const std::uint8_t* src, int sw, int sh, std::uint8_t* dib, int dw, int dh,
                 bool top_down) {
  if (!src || !dib || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
  const std::size_t stride = dib_stride(dw);
  const auto dib_row = [dh, top_down](int y) {
    return static_cast<std::size_t>(top_down ? y : dh - 1 - y);
  };
  if (sw == dw && sh == dh) {
    const std::size_t row = static_cast<std::size_t>(sw) * 3;
    for (int y = 0; y < dh; ++y) {
      std::memcpy(dib + stride * dib_row(y),
                  src + row * static_cast<std::size_t>(y), row);
    }
    return;
  }
  std::memset(dib, 0, stride * static_cast<std::size_t>(dh));
  const double scale = std::min(static_cast<double>(dw) / sw, static_cast<double>(dh) / sh);
  const int tw = std::max(1, std::min(dw, static_cast<int>(sw * scale)));
  const int th = std::max(1, std::min(dh, static_cast<int>(sh * scale)));
  const int ox = (dw - tw) / 2;
  const int oy = (dh - th) / 2;
  std::vector<int> xmap(static_cast<std::size_t>(tw));
  for (int x = 0; x < tw; ++x) xmap[static_cast<std::size_t>(x)] = x * sw / tw;
  for (int y = 0; y < th; ++y) {
    const std::uint8_t* srow = src + static_cast<std::size_t>(y * sh / th) * sw * 3;
    std::uint8_t* drow = dib + stride * dib_row(oy + y) +
                         static_cast<std::size_t>(ox) * 3;
    for (int x = 0; x < tw; ++x) {
      const std::uint8_t* p = srow + static_cast<std::size_t>(xmap[static_cast<std::size_t>(x)]) * 3;
      drow[0] = p[0];
      drow[1] = p[1];
      drow[2] = p[2];
      drow += 3;
    }
  }
}

namespace {

// 5x7 glyphs for the letters of "PHONECAM" and "NO SOURCE" (bit 4 = leftmost column).
struct Glyph {
  char ch;
  std::uint8_t rows[7];
};
constexpr Glyph kGlyphs[] = {
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
};

const Glyph* find_glyph(char c) {
  for (const auto& g : kGlyphs)
    if (g.ch == c) return &g;
  return nullptr;
}

struct Rgb {
  std::uint8_t r, g, b;
};

int text_width(const char* s, int scale) {
  int n = 0;
  for (; *s; ++s) ++n;
  return n == 0 ? 0 : (n * 6 - 1) * scale;
}

void draw_text(std::uint8_t* img, int w, int h, const char* s, int x, int y, int scale, Rgb c) {
  for (; *s; ++s, x += 6 * scale) {
    const Glyph* g = find_glyph(*s);
    if (!g) continue;
    for (int row = 0; row < 7; ++row) {
      for (int col = 0; col < 5; ++col) {
        if (!(g->rows[row] & (0x10 >> col))) continue;
        for (int dy = 0; dy < scale; ++dy) {
          const int py = y + row * scale + dy;
          if (py < 0 || py >= h) continue;
          for (int dx = 0; dx < scale; ++dx) {
            const int px = x + col * scale + dx;
            if (px < 0 || px >= w) continue;
            std::uint8_t* p = img + (static_cast<std::size_t>(py) * w + px) * 3;
            p[0] = c.b;
            p[1] = c.g;
            p[2] = c.r;
          }
        }
      }
    }
  }
}

}  // namespace

void render_no_source(std::uint8_t* img, int w, int h) {
  if (!img || w <= 0 || h <= 0) return;
  for (std::size_t i = 0, n = static_cast<std::size_t>(w) * h; i < n; ++i) {
    img[i * 3] = 0x1a;      // #15171a (BGR)
    img[i * 3 + 1] = 0x17;
    img[i * 3 + 2] = 0x15;
  }
  // Largest integer scale at which the title fits with some margin.
  int scale = std::max(1, h / 90);
  while (scale > 1 && text_width("PHONECAM", scale) > w * 9 / 10) --scale;
  const int title_w = text_width("PHONECAM", scale);
  const int title_h = 7 * scale;
  const int sub_scale = std::max(1, scale / 2);
  const int sub_h = 7 * sub_scale;
  const int gap = title_h / 2;
  const int block_h = title_h + gap + sub_h;
  const int top = (h - block_h) / 2;
  draw_text(img, w, h, "PHONECAM", (w - title_w) / 2, top, scale, {0x7e, 0xe0, 0xa8});
  draw_text(img, w, h, "NO SOURCE", (w - text_width("NO SOURCE", sub_scale)) / 2,
            top + title_h + gap, sub_scale, {0x9a, 0xa0, 0xa6});
}

}  // namespace phonecam
