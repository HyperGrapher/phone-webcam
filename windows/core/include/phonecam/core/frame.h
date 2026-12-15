// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>
#include <optional>

#include "phonecam/core/bytes.h"
#include "phonecam/core/crypto.h"

namespace phonecam {

enum class FrameType : std::uint8_t { Video = 1, Audio = 2, Control = 3, Ping = 4, Pong = 5 };

inline constexpr std::uint8_t kFlagKeyframe = 0x01;
inline constexpr std::uint8_t kFlagConfig = 0x02;

inline constexpr std::size_t kLengthFieldSize = 4;
inline constexpr std::size_t kFrameHeaderSize = 12;  // type, flags, reserved, seq
inline constexpr std::size_t kPtsSize = 8;
inline constexpr std::size_t kMinFrameLength = kFrameHeaderSize + kPtsSize + kGcmTagSize;  // 36
inline constexpr std::size_t kMaxFrameLength = 4u * 1024u * 1024u;  // value of the length field

struct DirectionKeys {
  std::array<std::uint8_t, kAesKeySize> key{};
  std::array<std::uint8_t, 4> iv{};
};

struct Frame {
  FrameType type{};
  std::uint8_t flags = 0;
  std::uint64_t seq = 0;
  std::int64_t pts_us = 0;
  Bytes body;
};

/// Encrypts and frames outgoing messages for one direction.
class FrameWriter {
 public:
  FrameWriter(const ICrypto& crypto, const DirectionKeys& keys) : crypto_(crypto), keys_(keys) {}

  /// Returns the wire bytes, or nullopt if the frame would exceed kMaxFrameLength
  /// or encryption failed. Consumes one sequence number only on success.
  std::optional<Bytes> seal(FrameType type, std::uint8_t flags, std::int64_t pts_us,
                            ByteSpan body);

  std::uint64_t next_seq() const noexcept { return seq_; }

 private:
  const ICrypto& crypto_;
  DirectionKeys keys_;
  std::uint64_t seq_ = 0;
};

enum class FrameError {
  None,
  TooLarge,     // length field above kMaxFrameLength
  TooSmall,     // length field below kMinFrameLength
  BadType,      // type not in 1..5
  BadReserved,  // reserved field not zero
  BadSeq,       // seq is not the expected next value
  AuthFailed,   // GCM tag mismatch
};

/// Incremental parser for one direction. Feed it whatever bytes arrive from the
/// socket; pull complete frames out. After an error it stays failed and the
/// caller must close the connection.
class FrameReader {
 public:
  enum class Status { NeedMore, Frame, Error };

  FrameReader(const ICrypto& crypto, const DirectionKeys& keys) : crypto_(crypto), keys_(keys) {}

  void push(ByteSpan data);
  Status next(Frame& out);

  FrameError error() const noexcept { return error_; }
  std::uint64_t expected_seq() const noexcept { return seq_; }
  std::size_t buffered() const noexcept { return buf_.size() - pos_; }

 private:
  Status fail(FrameError e) noexcept;

  const ICrypto& crypto_;
  DirectionKeys keys_;
  Bytes buf_;
  std::size_t pos_ = 0;
  std::uint64_t seq_ = 0;
  FrameError error_ = FrameError::None;
};

}  // namespace phonecam
