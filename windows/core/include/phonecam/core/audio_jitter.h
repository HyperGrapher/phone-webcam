// SPDX-License-Identifier: MIT
#pragma once
// Jitter buffer between the network (10 ms blocks of phone audio, arriving a little unevenly) and the
// audio device (pulls whatever it needs on its own clock). The buffer is also the audio delay used for
// lip sync: output starts only once `target_ms` of audio is queued.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace phonecam {

struct AudioJitterStats {
  double fill_ms = 0;
  int target_ms = 0;
  bool primed = false;
  std::uint64_t underruns = 0;  // device wanted more than we had: silence was inserted
  std::uint64_t drops = 0;      // too much queued (clock drift, burst): oldest audio was discarded
};

class AudioJitterBuffer {
 public:
  explicit AudioJitterBuffer(int sample_rate = 48000);

  /// Delay to hold, in milliseconds (clamped to 20..400). May change at any time.
  void set_target_ms(int ms);
  /// Phone audio, mono s16. Thread-safe.
  void push(const std::int16_t* samples, std::size_t count);
  /// Fills `out` completely: queued audio, or silence while (re)filling. Returns the number of real
  /// samples written. Thread-safe.
  std::size_t pull(std::int16_t* out, std::size_t count);
  /// Forget everything (new connection).
  void reset();
  AudioJitterStats stats() const;

 private:
  std::size_t ms_to_samples(double ms) const { return static_cast<std::size_t>(ms * rate_ / 1000.0); }

  const int rate_;
  mutable std::mutex mu_;
  std::deque<std::int16_t> q_;
  int target_ms_ = 60;
  bool primed_ = false;
  std::uint64_t underruns_ = 0;
  std::uint64_t drops_ = 0;
};

}  // namespace phonecam
