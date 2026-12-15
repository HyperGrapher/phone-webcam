// SPDX-License-Identifier: MIT
#pragma once
// Debug preview window (M3): connects to the phone, decodes H.264 and shows it with a stats
// overlay. Everything D3D11 lives on one worker thread that also owns the window.
#include <windows.h>

#include <atomic>
#include <string>
#include <thread>

namespace phonecam {

class PreviewSession {
 public:
  ~PreviewSession() { stop(); }
  /// Starts (or, if already running, brings the window to the front).
  void start(const std::string& host, unsigned short port);
  void stop();
  bool running() const { return running_; }

 private:
  void run(std::string host, unsigned short port);

  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<HWND> hwnd_{nullptr};
};

}  // namespace phonecam
