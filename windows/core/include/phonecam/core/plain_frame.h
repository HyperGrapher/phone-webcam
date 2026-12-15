// SPDX-License-Identifier: MIT
#pragma once
// Debug plaintext framing (M2-M4 only; removed in M5). Same header as the encrypted
// protocol but no encryption and no tag: u32 length = 12 + 8 + body.
#include <optional>

#include "phonecam/core/bytes.h"
#include "phonecam/core/frame.h"

namespace phonecam {

inline constexpr std::size_t kPlainMinFrameLength = kFrameHeaderSize + kPtsSize;  // 20

class PlainFrameWriter {
 public:
  std::optional<Bytes> seal(FrameType type, std::uint8_t flags, std::int64_t pts_us,
                            ByteSpan body);
  std::uint64_t next_seq() const noexcept { return seq_; }

 private:
  std::uint64_t seq_ = 0;
};

class PlainFrameReader {
 public:
  enum class Status { NeedMore, Frame, Error };

  void push(ByteSpan data);
  Status next(Frame& out);
  FrameError error() const noexcept { return error_; }

 private:
  Status fail(FrameError e) noexcept;

  Bytes buf_;
  std::size_t pos_ = 0;
  std::uint64_t seq_ = 0;
  FrameError error_ = FrameError::None;
};

}  // namespace phonecam
