// SPDX-License-Identifier: MIT
#pragma once
// Bounded queue of H.264 access units between the network thread and the decoder.
// If the decoder falls behind, delaying more frames only adds latency, so when the queue
// is deeper than max_depth everything is dropped and non-key frames are discarded until
// the next keyframe (which the caller then requests from the phone).
#include <cstdint>
#include <deque>

#include "phonecam/core/bytes.h"

namespace phonecam {

struct AccessUnit {
  Bytes data;
  std::int64_t pts_us = 0;
  std::int64_t recv_us = 0;  // PC clock when the last byte arrived
  bool keyframe = false;
};

class AuQueue {
 public:
  explicit AuQueue(std::size_t max_depth = 4) : max_depth_(max_depth) {}

  /// Returns true if the caller should ask the phone for a keyframe (we just began waiting).
  bool push(AccessUnit au);
  bool pop(AccessUnit& out);
  std::size_t size() const noexcept { return q_.size(); }
  bool waiting_for_keyframe() const noexcept { return wait_key_; }
  std::uint64_t dropped() const noexcept { return dropped_; }
  /// Set after the decoder fails: discard until the next keyframe.
  bool require_keyframe();

 private:
  std::size_t max_depth_;
  std::deque<AccessUnit> q_;
  bool wait_key_ = true;  // the decoder cannot start on a P frame
  std::uint64_t dropped_ = 0;
};

}  // namespace phonecam
