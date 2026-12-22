// SPDX-License-Identifier: MIT
#pragma once
// A sample queue between two clocks that holds a chosen delay. The producer and the consumer never run
// at exactly the same rate, so the fill is steered while the stream plays:
//  - small errors (clock drift): the output is resampled by at most 0.1 %, which cannot be heard;
//  - a changed target or a large lasting error: a few milliseconds of silence are inserted (more delay)
//    or samples are skipped (less delay), spread over several pulls;
//  - far above the target (a burst after a network stall): one hard trim back to the target.
// Not thread-safe: the owner locks.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <type_traits>

namespace phonecam {

template <class Sample>
class AdaptiveFifo {
 public:
  /// Above max_ms the queue is cut back to overflow_keep_ms (the consumer has stopped pulling).
  AdaptiveFifo(int rate, int max_ms, int overflow_keep_ms)
      : rate_(rate), max_(samples(max_ms)), keep_(samples(overflow_keep_ms)) {}

  void set_target_ms(int ms) { target_ = samples(ms); }

  void push(const Sample* data, std::size_t n) {
    q_.insert(q_.end(), data, data + n);
    if (q_.size() > max_) {
      discarded_ += q_.size() - keep_;
      drop_front(q_.size() - keep_);
      ++trims_;
    }
  }

  /// Fills `out` completely: queued audio, or silence while (re)filling. Returns the real samples written.
  std::size_t pull(Sample* out, std::size_t count) {
    if (!primed_) {
      if (q_.size() < target_ || q_.empty()) {
        std::fill(out, out + count, Sample{});
        return 0;
      }
      primed_ = true;
      applied_ = target_;
      error_ = 0;
      frac_ = 0;
    }

    // Fill error, measured before taking the block, smoothed over about a second.
    const double now_error = static_cast<double>(q_.size()) - static_cast<double>(target_);
    error_ += (now_error - error_) * std::min(1.0, static_cast<double>(count) / rate_);

    // A target that moved noticeably is followed at once, not at the slow resampling speed.
    const double moved = static_cast<double>(target_) - static_cast<double>(applied_);
    if (std::fabs(moved) >= static_cast<double>(samples(5))) {
      error_ = -moved;
      pending_ = -error_;  // positive: samples of delay still to add
      applied_ = target_;
    } else if (std::fabs(pending_) < 1 && std::fabs(error_) > static_cast<double>(samples(15))) {
      pending_ = -error_;
    }

    std::size_t silence = 0;
    if (std::fabs(pending_) >= 1) {
      const std::size_t step = std::min({static_cast<std::size_t>(std::fabs(pending_)), count / 2, samples(5)});
      if (pending_ > 0) {
        silence = step;
        pending_ -= static_cast<double>(step);
        error_ += static_cast<double>(step);
      } else {
        const std::size_t skip = std::min(step, q_.size() > count ? q_.size() - count : 0);
        drop_front(skip);
        pending_ += static_cast<double>(skip);
        error_ -= static_cast<double>(skip);
        if (skip == 0) pending_ = 0;
      }
      if (std::fabs(pending_) < 1) pending_ = 0;
    }

    const double full = static_cast<double>(samples(10));  // error at which the correction is strongest
    const double ratio = 1.0 + std::clamp(error_ / full, -1.0, 1.0) * kMaxRatio;

    std::fill(out, out + silence, Sample{});
    std::size_t real = silence;
    double pos = frac_;
    while (real < count) {
      const auto i = static_cast<std::size_t>(pos);
      if (i >= q_.size()) break;
      const double f = pos - static_cast<double>(i);
      const double a = static_cast<double>(q_[i]);
      const double b = static_cast<double>(q_[i + 1 < q_.size() ? i + 1 : i]);
      out[real++] = convert(a + (b - a) * f);
      pos += ratio;
    }
    const auto used = std::min(static_cast<std::size_t>(pos), q_.size());
    frac_ = pos - std::floor(pos);
    drop_front(used);
    if (real < count) {  // ran dry: wait until the target is refilled
      std::fill(out + real, out + count, Sample{});
      primed_ = false;
      pending_ = 0;
      ++underruns_;
    } else if (pending_ >= 0 && q_.size() > target_ + samples(40)) {  // not while already shortening
      discarded_ += q_.size() - target_;
      drop_front(q_.size() - target_);
      error_ = 0;
      pending_ = 0;
      ++trims_;
    }
    return real - silence;
  }

  void clear() {
    q_.clear();
    primed_ = false;
    pending_ = 0;
  }

  std::size_t size() const { return q_.size(); }
  bool primed() const { return primed_; }
  std::uint64_t underruns() const { return underruns_; }
  std::uint64_t trims() const { return trims_; }
  std::uint64_t discarded() const { return discarded_; }  // samples lost to trims

 private:
  static constexpr double kMaxRatio = 0.001;

  std::size_t samples(int ms) const { return static_cast<std::size_t>(rate_) * static_cast<std::size_t>(ms) / 1000; }
  void drop_front(std::size_t n) { q_.erase(q_.begin(), q_.begin() + static_cast<std::ptrdiff_t>(n)); }
  static Sample convert(double v) {
    if constexpr (std::is_integral_v<Sample>) {
      return static_cast<Sample>(std::lround(v));
    } else {
      return static_cast<Sample>(v);
    }
  }

  const int rate_;
  const std::size_t max_, keep_;
  std::deque<Sample> q_;
  std::size_t target_ = 0, applied_ = 0;
  bool primed_ = false;
  double error_ = 0, pending_ = 0, frac_ = 0;
  std::uint64_t underruns_ = 0, trims_ = 0, discarded_ = 0;
};

}  // namespace phonecam
