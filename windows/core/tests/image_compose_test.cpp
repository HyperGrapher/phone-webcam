#include <doctest/doctest.h>

#include <vector>

#include "phonecam/core/image_compose.h"

using namespace phonecam;

TEST_CASE("compose_dib flips rows and pads to 4 bytes for the same size") {
  // 2x2 image, top-down: row0 = A B, row1 = C D (3 bytes each).
  const std::uint8_t src[] = {1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4};
  CHECK(dib_stride(2) == 8);
  std::vector<std::uint8_t> dib(dib_size(2, 2), 0xEE);
  compose_dib(src, 2, 2, dib.data(), 2, 2);
  // Bottom-up: first DIB row is the image's last row.
  CHECK(dib[0] == 3);
  CHECK(dib[3] == 4);
  CHECK(dib[8] == 1);
  CHECK(dib[11] == 2);
}

TEST_CASE("compose_dib keeps the row order for a top-down target") {
  const std::uint8_t src[] = {1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4};
  std::vector<std::uint8_t> dib(dib_size(2, 2), 0xEE);
  compose_dib(src, 2, 2, dib.data(), 2, 2, true);
  CHECK(dib[0] == 1);
  CHECK(dib[8] == 3);

  // Scaled and letterboxed: a 4x2 source into 4x4 lands in rows 1 and 2 from the top.
  std::vector<std::uint8_t> wide(4 * 2 * 3, 100);
  for (int i = 0; i < 4 * 3; ++i) wide[static_cast<std::size_t>(i)] = 200;  // top row
  std::vector<std::uint8_t> out(dib_size(4, 4), 7);
  compose_dib(wide.data(), 4, 2, out.data(), 4, 4, true);
  CHECK(out[0] == 0);
  CHECK(out[dib_stride(4)] == 200);
  CHECK(out[2 * dib_stride(4)] == 100);
}

TEST_CASE("compose_dib letterboxes a wider source into a taller target") {
  // 4x2 white source into 4x4: scaled to 4x2, centred vertically, black bars above and below.
  std::vector<std::uint8_t> src(4 * 2 * 3, 255);
  std::vector<std::uint8_t> dib(dib_size(4, 4), 7);
  compose_dib(src.data(), 4, 2, dib.data(), 4, 4);
  const std::size_t stride = dib_stride(4);
  auto px = [&](int row_from_top, int x) {
    return dib[stride * static_cast<std::size_t>(3 - row_from_top) + static_cast<std::size_t>(x) * 3];
  };
  CHECK(px(0, 0) == 0);
  CHECK(px(1, 0) == 255);
  CHECK(px(1, 3) == 255);
  CHECK(px(2, 2) == 255);
  CHECK(px(3, 1) == 0);
}

TEST_CASE("compose_dib downscale keeps colours and never overruns") {
  std::vector<std::uint8_t> src(1920 * 1080 * 3, 128);
  std::vector<std::uint8_t> dib(dib_size(640, 480) + 16, 0xAB);
  compose_dib(src.data(), 1920, 1080, dib.data(), 640, 480);
  for (std::size_t i = dib_size(640, 480); i < dib.size(); ++i) CHECK(dib[i] == 0xAB);  // guard
  const std::size_t stride = dib_stride(640);
  CHECK(dib[stride * 240 + 3 * 320] == 128);  // centre
  CHECK(dib[stride * 5 + 3] == 0);            // letterbox bar (bottom rows of the DIB = bottom of image)
  compose_dib(nullptr, 10, 10, dib.data(), 10, 10);  // ignored, no crash
}

TEST_CASE("no-source picture has background, title and subtitle at many sizes") {
  for (auto wh : {std::pair{1280, 720}, std::pair{1920, 1080}, std::pair{640, 480},
                  std::pair{320, 240}, std::pair{160, 90}, std::pair{16, 16}, std::pair{4, 4}}) {
    const int w = wh.first, h = wh.second;
    std::vector<std::uint8_t> img(static_cast<std::size_t>(w) * h * 3 + 8, 0x55);
    render_no_source(img.data(), w, h);
    for (std::size_t i = static_cast<std::size_t>(w) * h * 3; i < img.size(); ++i) CHECK(img[i] == 0x55);
    if (w >= 160) {
      CHECK(img[0] == 0x1a);  // corner is the background colour (BGR)
      CHECK(img[2] == 0x15);
    }
    int accent = 0;
    for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
      if (img[i * 3] == 0xa8 && img[i * 3 + 1] == 0xe0 && img[i * 3 + 2] == 0x7e) ++accent;
    }
    if (w >= 160) CHECK(accent > 50);
  }
}
