// SPDX-License-Identifier: MIT
#include "phonecam/core/handshake.h"

#include <cstring>

namespace phonecam {
namespace {

constexpr std::uint8_t kMagic[4] = {'P', 'C', 'A', 'M'};
constexpr std::uint8_t kLabelPhone[] = {'p', 'h', 'o', 'n', 'e'};
constexpr std::uint8_t kLabelPc[] = {'p', 'c'};
constexpr std::uint8_t kInfo[] = {'p', 'h', 'o', 'n', 'e', 'c', 'a', 'm', ' ', 'v', '1'};

// Parses "PCAM" + version. Returns None on success.
HandshakeError check_preamble(const std::uint8_t* p) {
  if (std::memcmp(p, kMagic, 4) != 0) return HandshakeError::BadMagic;
  const std::uint16_t version = static_cast<std::uint16_t>(p[4] | (p[5] << 8));
  if (version != kHandshakeVersion) return HandshakeError::BadVersion;
  return HandshakeError::None;
}

void append(Bytes& b, const std::uint8_t* p, std::size_t n) { b.insert(b.end(), p, p + n); }

Mac phone_mac(const ICrypto& c, const PairKey& k, const Nonce& pc_nonce, const Nonce& phone_nonce) {
  return hmac_sha256_parts(c, k, {ByteSpan(kLabelPhone), pc_nonce, phone_nonce});
}
Mac pc_mac(const ICrypto& c, const PairKey& k, const Nonce& pc_nonce, const Nonce& phone_nonce) {
  return hmac_sha256_parts(c, k, {ByteSpan(kLabelPc), phone_nonce, pc_nonce});
}

}  // namespace

SessionKeys derive_session_keys(const ICrypto& c, const PairKey& pair_key, const Nonce& pc_nonce,
                                const Nonce& phone_nonce) {
  Bytes salt;
  salt.insert(salt.end(), pc_nonce.begin(), pc_nonce.end());
  salt.insert(salt.end(), phone_nonce.begin(), phone_nonce.end());
  const Bytes okm = hkdf_sha256(c, pair_key, salt, kInfo, 72);

  SessionKeys k;
  std::memcpy(k.p2c.key.data(), okm.data(), 32);
  std::memcpy(k.c2p.key.data(), okm.data() + 32, 32);
  std::memcpy(k.p2c.iv.data(), okm.data() + 64, 4);
  std::memcpy(k.c2p.iv.data(), okm.data() + 68, 4);
  return k;
}

// ------------------------------------------------------------------ PC side

PcHandshake::PcHandshake(const ICrypto& crypto, const PairKey& pair_key, const Id& pc_id,
                         const Nonce& pc_nonce)
    : crypto_(crypto), pair_key_(pair_key), pc_id_(pc_id), pc_nonce_(pc_nonce) {}

Bytes PcHandshake::hello() const {
  Bytes b;
  b.reserve(kHelloSize);
  append(b, kMagic, 4);
  b.push_back(kHandshakeVersion & 0xFF);
  b.push_back(kHandshakeVersion >> 8);
  b.insert(b.end(), pc_id_.begin(), pc_id_.end());
  b.insert(b.end(), pc_nonce_.begin(), pc_nonce_.end());
  return b;
}

HandshakeError PcHandshake::on_hello_ack(ByteSpan msg, Bytes& auth_out) {
  // hello() may be called any number of times before this; only one ack is accepted.
  if (state_ == State::Done || state_ == State::Failed) return HandshakeError::WrongState;
  auto fail = [this](HandshakeError e) {
    state_ = State::Failed;
    return e;
  };
  if (msg.size() != kHelloAckSize) return fail(HandshakeError::BadLength);
  if (auto e = check_preamble(msg.data()); e != HandshakeError::None) return fail(e);

  Id phone_id;
  Nonce phone_nonce;
  std::memcpy(phone_id.data(), msg.data() + 6, kIdSize);
  std::memcpy(phone_nonce.data(), msg.data() + 6 + kIdSize, kNonceSize);
  const ByteSpan their_mac = msg.subspan(6 + kIdSize + kNonceSize, kMacSize);

  const Mac expect = phone_mac(crypto_, pair_key_, pc_nonce_, phone_nonce);
  if (!constant_time_equal(expect, their_mac)) return fail(HandshakeError::BadMac);

  const Mac mine = pc_mac(crypto_, pair_key_, pc_nonce_, phone_nonce);
  auth_out.assign(mine.begin(), mine.end());
  phone_id_ = phone_id;
  keys_ = derive_session_keys(crypto_, pair_key_, pc_nonce_, phone_nonce);
  state_ = State::Done;
  return HandshakeError::None;
}

// --------------------------------------------------------------- phone side

PhoneHandshake::PhoneHandshake(const ICrypto& crypto, const PairKey& pair_key, const Id& phone_id,
                               const Nonce& phone_nonce, std::optional<Id> expected_pc_id)
    : crypto_(crypto),
      pair_key_(pair_key),
      phone_id_(phone_id),
      phone_nonce_(phone_nonce),
      expected_pc_id_(expected_pc_id) {}

HandshakeError PhoneHandshake::on_hello(ByteSpan msg, Bytes& ack_out) {
  if (state_ != State::Start) return HandshakeError::WrongState;
  auto fail = [this](HandshakeError e) {
    state_ = State::Failed;
    return e;
  };
  if (msg.size() != kHelloSize) return fail(HandshakeError::BadLength);
  if (auto e = check_preamble(msg.data()); e != HandshakeError::None) return fail(e);

  std::memcpy(pc_id_.data(), msg.data() + 6, kIdSize);
  std::memcpy(pc_nonce_.data(), msg.data() + 6 + kIdSize, kNonceSize);
  if (expected_pc_id_ && *expected_pc_id_ != pc_id_) return fail(HandshakeError::UnexpectedPeer);

  const Mac mac = phone_mac(crypto_, pair_key_, pc_nonce_, phone_nonce_);
  ack_out.clear();
  ack_out.reserve(kHelloAckSize);
  append(ack_out, kMagic, 4);
  ack_out.push_back(kHandshakeVersion & 0xFF);
  ack_out.push_back(kHandshakeVersion >> 8);
  ack_out.insert(ack_out.end(), phone_id_.begin(), phone_id_.end());
  ack_out.insert(ack_out.end(), phone_nonce_.begin(), phone_nonce_.end());
  ack_out.insert(ack_out.end(), mac.begin(), mac.end());
  state_ = State::WaitAuth;
  return HandshakeError::None;
}

HandshakeError PhoneHandshake::on_auth(ByteSpan msg) {
  if (state_ != State::WaitAuth) return HandshakeError::WrongState;
  if (msg.size() != kAuthSize) {
    state_ = State::Failed;
    return HandshakeError::BadLength;
  }
  const Mac expect = pc_mac(crypto_, pair_key_, pc_nonce_, phone_nonce_);
  if (!constant_time_equal(expect, msg)) {
    state_ = State::Failed;
    return HandshakeError::BadMac;
  }
  keys_ = derive_session_keys(crypto_, pair_key_, pc_nonce_, phone_nonce_);
  state_ = State::Done;
  return HandshakeError::None;
}

}  // namespace phonecam
