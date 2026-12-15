// SPDX-License-Identifier: MIT
#pragma once
// Connects to the phone (debug plaintext protocol), keeps reconnecting, and hands decoded-ready
// access units to the render thread. All socket I/O happens on the link's own thread.
#include <windows.h>

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "phonecam/core/au_queue.h"
#include "phonecam/core/caps.h"
#include "phonecam/core/clock_sync.h"
#include "phonecam/core/frame.h"
#include "phonecam/core/stats.h"

namespace phonecam {

enum class LinkState { Connecting, Connected };

struct LinkSnapshot {
  LinkState state = LinkState::Connecting;
  std::optional<PhoneCaps> caps;
  bool clock_ready = false;
  std::int64_t clock_offset_us = 0;  // phone minus PC
  std::int64_t rtt_us = 0;
  double video_fps = 0;
  double video_mbps = 0;
  double audio_per_s = 0;
  std::uint64_t dropped_au = 0;
  std::uint64_t connects = 0;
};

class PhoneLink {
 public:
  PhoneLink() = default;
  ~PhoneLink() { stop(); }

  void start(const std::string& host, std::uint16_t port);
  void stop();

  /// Signalled when an access unit is queued.
  HANDLE video_event() const { return event_; }
  bool pop_video(AccessUnit& out);
  /// The decoder failed or fell behind: flush and ask the phone for a keyframe.
  void need_keyframe();

  LinkSnapshot snapshot();
  std::int64_t to_pc_us(std::int64_t phone_us);

 private:
  void run();
  void handle_frame(const Frame& f, std::int64_t now_us, bool& want_keyframe);

  std::string host_;
  std::uint16_t port_ = 0;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> keyframe_requested_{false};
  HANDLE event_ = nullptr;

  std::mutex mu_;  // guards everything below
  AuQueue queue_{4};
  ClockSync clock_;
  LinkState state_ = LinkState::Connecting;
  std::optional<PhoneCaps> caps_;
  RateMeter video_rate_;
  RateMeter audio_rate_;
  std::uint64_t connects_ = 0;
};

}  // namespace phonecam
