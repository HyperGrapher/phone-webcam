// SPDX-License-Identifier: MIT
#pragma once
// PC sound path and the final microphone mix (M8): resampler, soft limiter, level meters and the
// mixer that feeds "CABLE Input". All portable and tested on Linux.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "phonecam/core/audio_jitter.h"

namespace phonecam {

enum class MicMode { Phone, PcSound, Both };

const char* mic_mode_name(MicMode m);                 // "phone", "pc", "both"
MicMode mic_mode_from_name(const std::string& name);  // unknown -> Phone

/// Averages interleaved float frames to mono.
void downmix_to_mono(const float* interleaved, std::size_t frames, int channels, std::vector<float>& mono);

/// Streaming linear-interpolation sample-rate converter (mono float). Keeps its position between calls,
/// so chunk boundaries are seamless.
class LinearResampler {
 public:
  LinearResampler(int in_rate, int out_rate);
  void process(const float* in, std::size_t n, std::vector<float>& out);
  void reset();

 private:
  double step_;  // input samples per output sample
  double pos_ = 0;  // position of the next output sample, relative to `prev_`/first input sample
  float prev_ = 0;
  bool have_prev_ = false;
};

/// Smooth limiter: untouched up to 0.8 full scale, then a tanh knee that never exceeds 1.0.
float soft_limit(float x);

/// Peak meter with slow decay. Thread-safe to read.
class LevelMeter {
 public:
  void update(float block_peak, std::size_t block_samples, int rate = 48000);
  float level() const { return level_; }  // 0..1, linear
  void reset() { level_ = 0; }

 private:
  std::atomic<float> level_{0};
};

/// 0..1 for drawing a bar: -60 dBFS (0) .. 0 dBFS (1).
float level_to_bar(float linear);

/// Endpoint names that must never be offered for loopback (it would feed the microphone back into itself).
bool is_vb_cable_name(const std::string& friendly_name);

struct MixerSettings {
  MicMode mode = MicMode::Phone;
  int phone_gain_pct = 100;  // 0..200
  int pc_gain_pct = 100;     // 0..200
  bool mute = false;
};

struct MixerLevels {
  float phone = 0, pc = 0, out = 0;  // linear peaks
  bool limiting = false;             // the limiter acted recently
  std::uint64_t pc_dropped = 0;      // PC audio discarded because it queued up
};

/// Reads phone audio from the jitter buffer, PC audio from its own bounded queue, mixes and limits.
/// `pull` is called by the render thread; `push_pc` by the loopback thread; settings by the UI thread.
class AudioMixer {
 public:
  explicit AudioMixer(AudioJitterBuffer& phone, int rate = 48000);

  void set(const MixerSettings& s);
  MixerSettings settings() const;

  /// PC sound, mono 48 kHz float (-1..1).
  void push_pc(const float* samples, std::size_t n);
  void reset_pc();
  /// Fills `out` (mono s16) with the mix. Always drains the phone buffer, even when the phone is not
  /// part of the mix, so it never grows stale.
  void pull(std::int16_t* out, std::size_t n);

  MixerLevels levels() const;

 private:
  AudioJitterBuffer& phone_;
  const int rate_;
  mutable std::mutex mu_;  // guards settings_ and pc_
  MixerSettings settings_;
  std::deque<float> pc_;
  std::uint64_t pc_dropped_ = 0;
  LevelMeter phone_meter_, pc_meter_, out_meter_;
  std::atomic<int> limiting_hold_{0};
  std::vector<std::int16_t> scratch_;
};

}  // namespace phonecam
