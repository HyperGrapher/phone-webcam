// SPDX-License-Identifier: MIT
#pragma once
// PC side of one connection, without any socket: feed it the bytes you receive, send the bytes it
// hands out. Runs the handshake (HELLO -> HELLO_ACK -> AUTH) and then the encrypted frames.
#include <optional>
#include <string>

#include "phonecam/core/bytes.h"
#include "phonecam/core/crypto.h"
#include "phonecam/core/frame.h"
#include "phonecam/core/handshake.h"

namespace phonecam {

enum class ChannelError {
  None,
  WrongKey,        // the phone's proof does not match our key: it is paired with another PC or key
  BadHandshake,    // malformed or unexpected handshake data
  UnexpectedPhone, // handshake fine, but a different phone than the one we paired with
  BadFrame,        // a frame failed authentication, ordering or size checks
};

class PcChannel {
 public:
  enum class Status { NeedMore, Frame, Error };

  /// expected_phone: when set, a phone with another id is refused.
  PcChannel(const ICrypto& crypto, const PairKey& key, const Id& pc_id, const Nonce& nonce,
            std::optional<Id> expected_phone = std::nullopt);

  /// The first bytes to send.
  Bytes hello() const { return hs_.hello(); }

  /// Feed received bytes. Handshake output (AUTH) becomes available through take_output().
  void push(ByteSpan data);
  /// Returns Frame once per decoded frame (after the handshake completed).
  Status next(Frame& out);
  /// Bytes the caller must send now (the AUTH message), empty when there are none.
  Bytes take_output();

  bool established() const noexcept { return established_; }
  ChannelError error() const noexcept { return error_; }
  const Id& phone_id() const noexcept { return hs_.phone_id(); }

  /// Seals one frame to the phone. nullopt before the handshake completed.
  std::optional<Bytes> seal(FrameType type, std::uint8_t flags, std::int64_t pts_us, ByteSpan body);

 private:
  const ICrypto& crypto_;
  PcHandshake hs_;
  std::optional<Id> expected_phone_;
  Bytes pending_;   // handshake bytes received so far
  Bytes output_;
  bool established_ = false;
  ChannelError error_ = ChannelError::None;
  std::optional<FrameReader> reader_;
  std::optional<FrameWriter> writer_;
};

}  // namespace phonecam
