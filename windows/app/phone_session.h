// SPDX-License-Identifier: MIT
#pragma once
// One phone session (M3, M4): connects to the phone, decodes H.264, feeds the PhoneCam virtual
// camera and optionally shows a preview window with a stats overlay. Everything D3D11 lives on
// one worker thread that also owns the preview window.
#include <windows.h>

#include <atomic>
#include <string>
#include <thread>

namespace phonecam {

struct SessionOptions {
  int out_width = 1280;    // virtual camera size (multiple of 4)
  int out_height = 720;
  float out_fps = 30.0f;
  bool show_preview = true;
};

class PhoneSession {
 public:
  ~PhoneSession() { stop(); }
  /// Starts a session. If one is already running, just shows its preview window.
  void start(const std::string& host, unsigned short port, const SessionOptions& options);
  /// Shows (or brings forward) the preview window of the running session.
  void show_preview();
  void stop();
  bool running() const { return running_; }

 private:
  void run(std::string host, unsigned short port, SessionOptions options);

  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<HWND> hwnd_{nullptr};
};

}  // namespace phonecam
