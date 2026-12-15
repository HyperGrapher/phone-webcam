// SPDX-License-Identifier: MIT
#include "phonecam/core/clock_sync.h"

#include <algorithm>
#include <vector>

namespace phonecam {

void ClockSync::add_sample(std::int64_t pc_send_us, std::int64_t pc_recv_us,
                           std::int64_t phone_us) {
  if (pc_recv_us < pc_send_us) return;  // clock went backwards; ignore the sample
  offsets_.push_back(phone_us - (pc_send_us + (pc_recv_us - pc_send_us) / 2));
  rtts_.push_back(pc_recv_us - pc_send_us);
  if (offsets_.size() > kWindow) offsets_.pop_front();
  if (rtts_.size() > kWindow) rtts_.pop_front();
}

std::int64_t ClockSync::median(const std::deque<std::int64_t>& d) {
  if (d.empty()) return 0;
  std::vector<std::int64_t> v(d.begin(), d.end());
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

std::int64_t ClockSync::offset_us() const {
  // Samples with a long round trip were probably queued behind video on the phone, which
  // biases them; use only those at or below the median RTT.
  const std::int64_t limit = median(rtts_);
  std::deque<std::int64_t> good;
  for (std::size_t i = 0; i < offsets_.size(); ++i)
    if (rtts_[i] <= limit) good.push_back(offsets_[i]);
  return median(good);
}
std::int64_t ClockSync::rtt_us() const { return median(rtts_); }

}  // namespace phonecam
