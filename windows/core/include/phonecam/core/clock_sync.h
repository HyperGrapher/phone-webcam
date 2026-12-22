// SPDX-License-Identifier: MIT
#pragma once
// Estimates the phone clock offset from ping/pong (architecture section 6): the PC sends a
// ping at pc time t0, the phone replies with its clock p, the PC receives at t1.
// offset = p - (t0 + t1) / 2 (phone minus PC); the estimate is the median of the last 20.
#include <cstdint>
#include <deque>

namespace phonecam {

class ClockSync {
 public:
  static constexpr std::size_t kWindow = 20;

  void add_sample(std::int64_t pc_send_us, std::int64_t pc_recv_us, std::int64_t phone_us);

  bool ready() const noexcept { return !offsets_.empty(); }
  /// phone clock minus PC clock, microseconds (median of recent samples).
  std::int64_t offset_us() const noexcept { return offset_; }
  /// Round trip time, microseconds (median of recent samples).
  std::int64_t rtt_us() const noexcept { return rtt_; }
  /// Converts a phone timestamp to the PC clock.
  std::int64_t to_pc_us(std::int64_t phone_us) const { return phone_us - offset_us(); }

 private:
  void update();
  static std::int64_t median(const std::deque<std::int64_t>& d);
  std::deque<std::int64_t> offsets_;
  std::deque<std::int64_t> rtts_;
  std::int64_t offset_ = 0, rtt_ = 0;  // medians, worked out when a sample arrives
};

}  // namespace phonecam
