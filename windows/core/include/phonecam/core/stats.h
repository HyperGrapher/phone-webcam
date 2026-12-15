// SPDX-License-Identifier: MIT
#pragma once
// Rolling statistics for the preview overlay. Times are caller-supplied microseconds so
// the code is deterministic in tests.
#include <cstdint>
#include <deque>
#include <utility>

namespace phonecam {

/// Events per second and bytes per second over a sliding window.
class RateMeter {
 public:
  explicit RateMeter(std::int64_t window_us = 1'000'000) : window_us_(window_us) {}
  void add(std::int64_t now_us, std::uint32_t bytes = 0);
  double per_second(std::int64_t now_us);   // events/s
  double bits_per_second(std::int64_t now_us);

 private:
  void trim(std::int64_t now_us);
  std::int64_t window_us_;
  std::deque<std::pair<std::int64_t, std::uint32_t>> events_;
  std::uint64_t bytes_ = 0;
};

/// Average and maximum of a value (for example delay in microseconds) over a sliding window.
class WindowStat {
 public:
  explicit WindowStat(std::int64_t window_us = 1'000'000) : window_us_(window_us) {}
  void add(std::int64_t now_us, std::int64_t value);
  double average(std::int64_t now_us);
  std::int64_t maximum(std::int64_t now_us);

 private:
  void trim(std::int64_t now_us);
  std::int64_t window_us_;
  std::deque<std::pair<std::int64_t, std::int64_t>> samples_;
};

}  // namespace phonecam
