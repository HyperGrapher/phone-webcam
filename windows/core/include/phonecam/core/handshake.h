// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <optional>

#include "phonecam/core/bytes.h"
#include "phonecam/core/crypto.h"
#include "phonecam/core/frame.h"

namespace phonecam {

inline constexpr std::size_t kIdSize = 16;
inline constexpr std::size_t kNonceSize = 32;
inline constexpr std::uint16_t kHandshakeVersion = 1;
inline constexpr std::size_t kHelloSize = 4 + 2 + kIdSize + kNonceSize;              // 54
inline constexpr std::size_t kHelloAckSize = 4 + 2 + kIdSize + kNonceSize + kMacSize;  // 86
inline constexpr std::size_t kAuthSize = kMacSize;                                    // 32

using Id = std::array<std::uint8_t, kIdSize>;
using Nonce = std::array<std::uint8_t, kNonceSize>;
using PairKey = std::array<std::uint8_t, 32>;

enum class Role { Pc, Phone };

/// Keys for both directions. p2c = phone to PC, c2p = PC to phone.
struct SessionKeys {
  DirectionKeys p2c;
  DirectionKeys c2p;
  const DirectionKeys& send(Role r) const noexcept { return r == Role::Pc ? c2p : p2c; }
  const DirectionKeys& recv(Role r) const noexcept { return r == Role::Pc ? p2c : c2p; }
};

/// HKDF-SHA256(ikm = pair_key, salt = pc_nonce || phone_nonce, info = "phonecam v1"),
/// 72 bytes split as k_p2c[32] k_c2p[32] iv_p2c[4] iv_c2p[4].
SessionKeys derive_session_keys(const ICrypto& c, const PairKey& pair_key, const Nonce& pc_nonce,
                                const Nonce& phone_nonce);

enum class HandshakeError {
  None,
  BadLength,
  BadMagic,
  BadVersion,
  BadMac,
  UnexpectedPeer,  // phone only: HELLO from a PC id we are not paired with
  WrongState,      // method called out of order
};

/// PC side (client). Sequence: hello() -> send; read kHelloAckSize bytes ->
/// on_hello_ack(), which yields the AUTH bytes to send; then keys() are valid.
/// The nonce must come from a CSPRNG and be fresh per connection.
class PcHandshake {
 public:
  PcHandshake(const ICrypto& crypto, const PairKey& pair_key, const Id& pc_id,
              const Nonce& pc_nonce);

  Bytes hello() const;
  HandshakeError on_hello_ack(ByteSpan msg, Bytes& auth_out);

  bool complete() const noexcept { return state_ == State::Done; }
  const Id& phone_id() const noexcept { return phone_id_; }
  const SessionKeys& keys() const noexcept { return keys_; }

 private:
  enum class State { Start, WaitAck, Done, Failed };
  const ICrypto& crypto_;
  PairKey pair_key_;
  Id pc_id_;
  Nonce pc_nonce_;
  Id phone_id_{};
  SessionKeys keys_{};
  State state_ = State::Start;
};

/// Phone side (server). Sequence: read kHelloSize bytes -> on_hello() yields
/// HELLO_ACK bytes; read kAuthSize bytes -> on_auth(); then keys() are valid.
class PhoneHandshake {
 public:
  /// expected_pc_id: when set, a HELLO from any other PC is rejected.
  PhoneHandshake(const ICrypto& crypto, const PairKey& pair_key, const Id& phone_id,
                 const Nonce& phone_nonce, std::optional<Id> expected_pc_id = std::nullopt);

  HandshakeError on_hello(ByteSpan msg, Bytes& ack_out);
  HandshakeError on_auth(ByteSpan msg);

  bool complete() const noexcept { return state_ == State::Done; }
  const Id& pc_id() const noexcept { return pc_id_; }
  const SessionKeys& keys() const noexcept { return keys_; }

 private:
  enum class State { Start, WaitAuth, Done, Failed };
  const ICrypto& crypto_;
  PairKey pair_key_;
  Id phone_id_;
  Nonce phone_nonce_;
  std::optional<Id> expected_pc_id_;
  Id pc_id_{};
  Nonce pc_nonce_{};
  SessionKeys keys_{};
  State state_ = State::Start;
};

}  // namespace phonecam
