// SPDX-License-Identifier: MIT
#pragma once
// Plays the jitter buffer into a Windows playback endpoint ("CABLE Input") with WASAPI, shared mode,
// event driven. The stream is 48 kHz mono 16-bit; Windows converts it to the device format.
#include <windows.h>

#include <atomic>
#include <string>
#include <thread>

#include <cstdint>
#include <functional>

namespace phonecam {

class WasapiRender {
 public:
  ~WasapiRender() { close(); }

  /// Opens the endpoint with this id and starts the render thread. False on failure; error() says why.
  using PullFn = std::function<void(std::int16_t* out, std::size_t frames)>;  // fills `out` completely
  bool open(const std::wstring& endpoint_id, PullFn pull);
  void close();
  bool running() const { return running_; }
  /// True once the device went away (unplugged, driver restarted): close() and open() again.
  bool failed() const { return failed_; }
  const std::wstring& error() const { return error_; }
  /// Size of the device buffer in milliseconds.
  int buffer_ms() const { return buffer_ms_; }

 private:
  void run(HANDLE ready);

  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> running_{false};
  std::atomic<bool> failed_{false};
  std::atomic<int> buffer_ms_{0};
  std::wstring error_;
  std::wstring id_;
  PullFn pull_;
  HANDLE ready_ = nullptr;   // signalled when the thread finished starting (or failed)
  bool start_ok_ = false;
};

}  // namespace phonecam
