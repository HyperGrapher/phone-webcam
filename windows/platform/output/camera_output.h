// SPDX-License-Identifier: MIT
#pragma once
// The app's end of the PhoneCam virtual camera: owns the shared frame buffer that the DirectShow
// filter (loaded in Zoom, Chrome, OBS...) reads.
#include <cstdint>

namespace phonecam {

class CameraOutput {
 public:
  ~CameraOutput() { close(); }
  /// Creates the shared memory (size must be a multiple of 4). False if it could not be created.
  bool open(int width, int height, float fps);
  void close();
  bool is_open() const { return camera_ != nullptr; }
  /// Why the last open() failed, as a sentence for the user.
  const wchar_t* error_text() const;
  /// A program has the camera open (the filter's heartbeat is alive).
  bool consumer_connected() const;
  /// bgr is width*height*3 bytes, top-down.
  void send(const std::uint8_t* bgr);
  int width() const { return width_; }
  int height() const { return height_; }

 private:
  void* camera_ = nullptr;
  int width_ = 0, height_ = 0;
};

}  // namespace phonecam
