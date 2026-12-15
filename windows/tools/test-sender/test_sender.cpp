// SPDX-License-Identifier: MIT
// Developer tool: feeds the PhoneCam virtual camera with a moving test pattern, so the camera can
// be checked in Zoom/OBS/Chrome (and in CI) without a phone.
//   PhoneCamTestSender.exe [--seconds N] [--size 1280x720] [--fps 30]
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "SenderAPI.h"

int main(int argc, char** argv) {
  int seconds = 0, w = 1280, h = 720;
  float fps = 30.0f;
  for (int i = 1; i + 1 < argc; ++i) {
    if (!std::strcmp(argv[i], "--seconds")) seconds = std::atoi(argv[i + 1]);
    if (!std::strcmp(argv[i], "--size")) std::sscanf(argv[i + 1], "%dx%d", &w, &h);
    if (!std::strcmp(argv[i], "--fps")) fps = static_cast<float>(std::atof(argv[i + 1]));
  }
  void* cam = pcam::sender::CreateCamera(w, h, fps);
  if (!cam) {
    std::fprintf(stderr, "could not create the camera (is PhoneCam.exe or another sender running?)\n");
    return 2;
  }
  std::printf("sending %dx%d @%.0f; open the PhoneCam camera now\n", w, h, fps);
  std::fflush(stdout);

  // Eight colour bars (BGR) with a white vertical line that sweeps across.
  static const unsigned char bars[8][3] = {{255, 255, 255}, {0, 255, 255}, {255, 255, 0},
                                           {0, 255, 0},     {255, 0, 255}, {0, 0, 255},
                                           {255, 0, 0},     {0, 0, 0}};
  std::vector<unsigned char> img(static_cast<size_t>(w) * h * 3);
  const auto start = std::chrono::steady_clock::now();
  auto next = start;
  for (long frame = 0;; ++frame) {
    const auto now = std::chrono::steady_clock::now();
    if (seconds && now - start > std::chrono::seconds(seconds)) break;
    const int line = static_cast<int>((frame * 8) % w);
    for (int y = 0; y < h; ++y) {
      unsigned char* row = &img[static_cast<size_t>(y) * w * 3];
      for (int x = 0; x < w; ++x) {
        const unsigned char* c = bars[x * 8 / w];
        const bool on_line = x >= line && x < line + 6;
        row[x * 3 + 0] = on_line ? 255 : c[0];
        row[x * 3 + 1] = on_line ? 255 : c[1];
        row[x * 3 + 2] = on_line ? 255 : c[2];
      }
    }
    // Frame counter as a block code in the top-left corner: bit i = 8x8 white/black cell.
    for (int bit = 0; bit < 16; ++bit) {
      const unsigned char v = (frame >> bit) & 1 ? 255 : 0;
      for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
          unsigned char* p = &img[(static_cast<size_t>(y) * w + bit * 8 + x) * 3];
          p[0] = p[1] = p[2] = v;
        }
    }
    pcam::sender::SendFrame(cam, img.data());
    next += std::chrono::microseconds(static_cast<long long>(1e6 / fps));
    std::this_thread::sleep_until(next);
  }
  pcam::sender::DeleteCamera(cam);
  return 0;
}
