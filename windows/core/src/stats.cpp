// SPDX-License-Identifier: MIT
#include "phonecam/core/stats.h"

#include <algorithm>

namespace phonecam {

void RateMeter::trim(std::int64_t now_us) {
  while (!events_.empty() && events_.front().first <= now_us - window_us_) {
    bytes_ -= events_.front().second;
    events_.pop_front();
  }
}
void RateMeter::add(std::int64_t now_us, std::uint32_t bytes) {
  events_.emplace_back(now_us, bytes);
  bytes_ += bytes;
  trim(now_us);
}
double RateMeter::per_second(std::int64_t now_us) {
  trim(now_us);
  return static_cast<double>(events_.size()) * 1e6 / static_cast<double>(window_us_);
}
double RateMeter::bits_per_second(std::int64_t now_us) {
  trim(now_us);
  return static_cast<double>(bytes_) * 8.0 * 1e6 / static_cast<double>(window_us_);
}

void WindowStat::trim(std::int64_t now_us) {
  while (!samples_.empty() && samples_.front().first <= now_us - window_us_) samples_.pop_front();
}
void WindowStat::add(std::int64_t now_us, std::int64_t value) {
  samples_.emplace_back(now_us, value);
  trim(now_us);
}
double WindowStat::average(std::int64_t now_us) {
  trim(now_us);
  if (samples_.empty()) return 0.0;
  double sum = 0;
  for (auto& s : samples_) sum += static_cast<double>(s.second);
  return sum / static_cast<double>(samples_.size());
}
std::int64_t WindowStat::maximum(std::int64_t now_us) {
  trim(now_us);
  std::int64_t m = 0;
  for (auto& s : samples_) m = std::max(m, s.second);
  return m;
}

}  // namespace phonecam
