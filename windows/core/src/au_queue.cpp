// SPDX-License-Identifier: MIT
#include "phonecam/core/au_queue.h"

namespace phonecam {

bool AuQueue::push(AccessUnit au) {
  if (wait_key_) {
    if (!au.keyframe) {
      ++dropped_;
      return false;
    }
    wait_key_ = false;
  }
  q_.push_back(std::move(au));
  if (q_.size() > max_depth_) {
    // Too far behind: keep only the newest keyframe-led data if the newest is a keyframe.
    if (q_.back().keyframe) {
      dropped_ += q_.size() - 1;
      AccessUnit last = std::move(q_.back());
      q_.clear();
      q_.push_back(std::move(last));
      return false;
    }
    dropped_ += q_.size();
    q_.clear();
    wait_key_ = true;
    return true;
  }
  return false;
}

bool AuQueue::pop(AccessUnit& out) {
  if (q_.empty()) return false;
  out = std::move(q_.front());
  q_.pop_front();
  return true;
}

bool AuQueue::require_keyframe() {
  const bool was = wait_key_;
  q_.clear();
  wait_key_ = true;
  return !was;
}

}  // namespace phonecam
