// SPDX-License-Identifier: MIT
#include "phonecam/core/audio_jitter.h"

#include <algorithm>

namespace phonecam {
namespace {
constexpr int kMinTargetMs = 20;
constexpr int kMaxTargetMs = 400;
constexpr double kMaxQueueMs = 1000;
constexpr double kHighBandMs = 40;  // allowed excess over the target before audio is dropped
}  // namespace

AudioJitterBuffer::AudioJitterBuffer(int sample_rate) : rate_(sample_rate) {}

void AudioJitterBuffer::set_target_ms(int ms) {
  std::lock_guard<std::mutex> lk(mu_);
  target_ms_ = std::clamp(ms, kMinTargetMs, kMaxTargetMs);
}

void AudioJitterBuffer::push(const std::int16_t* samples, std::size_t count) {
  std::lock_guard<std::mutex> lk(mu_);
  q_.insert(q_.end(), samples, samples + count);
  const std::size_t max_q = ms_to_samples(kMaxQueueMs);
  if (q_.size() > max_q) {
    q_.erase(q_.begin(), q_.begin() + static_cast<std::ptrdiff_t>(q_.size() - max_q));
    ++drops_;
  }
}

std::size_t AudioJitterBuffer::pull(std::int16_t* out, std::size_t count) {
  std::lock_guard<std::mutex> lk(mu_);
  const std::size_t target = ms_to_samples(target_ms_);
  if (!primed_ && q_.size() >= target && !q_.empty()) primed_ = true;

  std::size_t real = 0;
  if (primed_) {
    real = std::min(count, q_.size());
    std::copy_n(q_.begin(), real, out);
    q_.erase(q_.begin(), q_.begin() + static_cast<std::ptrdiff_t>(real));
    if (real < count) {  // ran dry: wait until the target is refilled
      primed_ = false;
      ++underruns_;
    }
  }
  std::fill(out + real, out + count, std::int16_t{0});

  // Too much queued (the phone clock runs faster than ours, or a burst arrived): jump back to the
  // target by discarding the oldest audio, once, instead of letting the delay grow forever.
  if (primed_ && q_.size() > target + ms_to_samples(kHighBandMs)) {
    const std::size_t excess = q_.size() - target;
    q_.erase(q_.begin(), q_.begin() + static_cast<std::ptrdiff_t>(excess));
    ++drops_;
  }
  return real;
}

void AudioJitterBuffer::reset() {
  std::lock_guard<std::mutex> lk(mu_);
  q_.clear();
  primed_ = false;
}

AudioJitterStats AudioJitterBuffer::stats() const {
  std::lock_guard<std::mutex> lk(mu_);
  AudioJitterStats s;
  s.fill_ms = static_cast<double>(q_.size()) * 1000.0 / rate_;
  s.target_ms = target_ms_;
  s.primed = primed_;
  s.underruns = underruns_;
  s.drops = drops_;
  return s;
}

}  // namespace phonecam
