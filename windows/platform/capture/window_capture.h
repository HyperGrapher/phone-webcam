// SPDX-License-Identifier: MIT
#pragma once
// One window with Windows.Graphics.Capture (Windows 10 1803 or newer). The yellow border Windows draws
// around a captured window cannot be removed on Windows 10.
#include <d3d11.h>

#include <memory>
#include <string>

#include "../common/com_ptr.h"
#include "../decode/h264_decoder.h"

namespace phonecam {

class WindowCapture {
 public:
  WindowCapture();
  ~WindowCapture();
  WindowCapture(const WindowCapture&) = delete;
  WindowCapture& operator=(const WindowCapture&) = delete;

  static bool supported();
  bool open(ID3D11Device* device, HWND window, bool cursor);
  /// The newest picture of the window (repeats the last one if the window did not change).
  bool grab(DecodedFrame& out);
  const std::wstring& error() const { return error_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::wstring error_;
};

}  // namespace phonecam
