// SPDX-License-Identifier: MIT
#pragma once
// Jitter buffer between the network (10 ms blocks of phone audio, arriving a little unevenly) and the
// audio device (pulls whatever it needs on its own clock). The buffer is also the audio delay used for
// lip sync: output starts only once `target_ms` of audio is queued, and the fill follows the target
// while the stream plays (see adaptive_fifo.h).
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "phonecam/core/adaptive_fifo.h"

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
  const int rate_;
  mutable std::mutex mu_;
  AdaptiveFifo<std::int16_t> q_;
  int target_ms_ = 60;
};

}  // namespace phonecam
