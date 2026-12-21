// SPDX-License-Identifier: MIT
#include "phonecam/core/audio_jitter.h"

#include <algorithm>

namespace phonecam {
namespace {
constexpr int kMinTargetMs = 20;
constexpr int kMaxTargetMs = 400;
constexpr int kMaxQueueMs = 1000;
}  // namespace

AudioJitterBuffer::AudioJitterBuffer(int sample_rate) : rate_(sample_rate), q_(sample_rate, kMaxQueueMs, kMaxQueueMs) {
  q_.set_target_ms(target_ms_);
}

void AudioJitterBuffer::set_target_ms(int ms) {
  std::lock_guard<std::mutex> lk(mu_);
  target_ms_ = std::clamp(ms, kMinTargetMs, kMaxTargetMs);
  q_.set_target_ms(target_ms_);
}

void AudioJitterBuffer::push(const std::int16_t* samples, std::size_t count) {
  std::lock_guard<std::mutex> lk(mu_);
  q_.push(samples, count);
}

std::size_t AudioJitterBuffer::pull(std::int16_t* out, std::size_t count) {
  std::lock_guard<std::mutex> lk(mu_);
  return q_.pull(out, count);
}

void AudioJitterBuffer::reset() {
  std::lock_guard<std::mutex> lk(mu_);
  q_.clear();
}

AudioJitterStats AudioJitterBuffer::stats() const {
  std::lock_guard<std::mutex> lk(mu_);
  AudioJitterStats s;
  s.fill_ms = static_cast<double>(q_.size()) * 1000.0 / rate_;
  s.target_ms = target_ms_;
  s.primed = q_.primed();
  s.underruns = q_.underruns();
  s.drops = q_.trims();
  return s;
}

}  // namespace phonecam
