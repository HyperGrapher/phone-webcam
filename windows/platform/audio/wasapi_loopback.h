// SPDX-License-Identifier: MIT
#pragma once
// Captures what an output device is playing (WASAPI loopback), converts it to mono 48 kHz float and hands
// it to a sink. Used for the "PC sound" microphone modes.
#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace phonecam {

class WasapiLoopback {
 public:
  using Sink = std::function<void(const float* mono48k, std::size_t frames)>;
  ~WasapiLoopback() { close(); }

  /// `endpoint_id` empty = the Windows default playback device. False on failure; error() says why.
  bool open(const std::wstring& endpoint_id, Sink sink);
  void close();
  bool running() const { return running_; }
  /// True once the device went away: close() and open() again.
  bool failed() const { return failed_; }
  const std::wstring& error() const { return error_; }
  const std::wstring& endpoint_id() const { return id_; }

 private:
  void run(HANDLE ready);

  std::thread thread_;
  std::atomic<bool> stop_{false}, running_{false}, failed_{false};
  std::wstring error_, id_;
  Sink sink_;
  HANDLE ready_ = nullptr;
  bool start_ok_ = false;
};

}  // namespace phonecam
