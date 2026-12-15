// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include "phonecam/core/pc_channel.h"
#include "test_util.h"

using namespace phonecam;

namespace {
struct Fixture {
  PairKey key{};
  Id pc{}, phone{};
  Nonce pc_nonce{}, phone_nonce{};
  Fixture() {
    for (std::size_t i = 0; i < key.size(); ++i) key[i] = static_cast<std::uint8_t>(i + 1);
    for (std::size_t i = 0; i < 16; ++i) { pc[i] = static_cast<std::uint8_t>(100 + i); phone[i] = static_cast<std::uint8_t>(50 + i); }
    for (std::size_t i = 0; i < 32; ++i) { pc_nonce[i] = 7; phone_nonce[i] = static_cast<std::uint8_t>(i); }
  }
};

Bytes cat(Bytes a, const Bytes& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}
}  // namespace

TEST_CASE("PcChannel: handshake, then frames both ways, even when bytes arrive split") {
  Fixture f;
  PcChannel pc(testutil::crypto(), f.key, f.pc, f.pc_nonce);
  PhoneHandshake phone(testutil::crypto(), f.key, f.phone, f.phone_nonce, f.pc);

  Bytes ack;
  REQUIRE(phone.on_hello(pc.hello(), ack) == HandshakeError::None);

  // The phone's first frame follows the HELLO_ACK immediately; deliver everything one byte at a time
  // until the handshake is done.
  const SessionKeys keys = derive_session_keys(testutil::crypto(), f.key, f.pc_nonce, f.phone_nonce);
  FrameWriter phone_writer(testutil::crypto(), keys.send(Role::Phone));
  const Bytes caps_text = {'{', '}'};
  const auto frame = phone_writer.seal(FrameType::Control, 0, 5, caps_text);
  REQUIRE(frame.has_value());
  const Bytes stream = cat(ack, *frame);

  Frame got;
  bool have_frame = false;
  for (std::uint8_t b : stream) {
    pc.push(ByteSpan(&b, 1));
    if (pc.next(got) == PcChannel::Status::Frame) have_frame = true;
  }
  REQUIRE(pc.established());
  REQUIRE(have_frame);
  CHECK(got.type == FrameType::Control);
  CHECK(got.pts_us == 5);
  CHECK(got.body == caps_text);
  CHECK(pc.phone_id() == f.phone);

  const Bytes auth = pc.take_output();
  CHECK(auth.size() == kAuthSize);
  CHECK(pc.take_output().empty());
  CHECK(phone.on_auth(auth) == HandshakeError::None);

  // PC -> phone frame decrypts on the phone side.
  const auto ping = pc.seal(FrameType::Ping, 0, 42, {});
  REQUIRE(ping.has_value());
  FrameReader phone_reader(testutil::crypto(), keys.recv(Role::Phone));
  phone_reader.push(*ping);
  Frame pf;
  REQUIRE(phone_reader.next(pf) == FrameReader::Status::Frame);
  CHECK(pf.type == FrameType::Ping);
  CHECK(pf.pts_us == 42);
}

TEST_CASE("PcChannel: all bytes in one push, handshake leftovers become frames") {
  Fixture f;
  PcChannel pc(testutil::crypto(), f.key, f.pc, f.pc_nonce);
  PhoneHandshake phone(testutil::crypto(), f.key, f.phone, f.phone_nonce);
  Bytes ack;
  REQUIRE(phone.on_hello(pc.hello(), ack) == HandshakeError::None);
  FrameWriter w(testutil::crypto(), derive_session_keys(testutil::crypto(), f.key, f.pc_nonce, f.phone_nonce).send(Role::Phone));
  Bytes stream = ack;
  for (int i = 0; i < 3; ++i) {
    const auto fr = w.seal(FrameType::Audio, 0, i, Bytes(480, 1));
    stream.insert(stream.end(), fr->begin(), fr->end());
  }
  pc.push(stream);
  Frame got;
  int n = 0;
  while (pc.next(got) == PcChannel::Status::Frame) CHECK(got.pts_us == n++);
  CHECK(n == 3);
  CHECK(pc.error() == ChannelError::None);
}

TEST_CASE("PcChannel: wrong key, wrong phone, tampering") {
  Fixture f;
  {
    PairKey other = f.key;
    other[0] ^= 1;
    PcChannel pc(testutil::crypto(), other, f.pc, f.pc_nonce);
    PhoneHandshake phone(testutil::crypto(), f.key, f.phone, f.phone_nonce);  // phone has the real key
    Bytes ack;
    REQUIRE(phone.on_hello(PcHandshake(testutil::crypto(), other, f.pc, f.pc_nonce).hello(), ack) == HandshakeError::None);
    pc.push(ack);
    CHECK_FALSE(pc.established());
    CHECK(pc.error() == ChannelError::WrongKey);
    Frame x;
    CHECK(pc.next(x) == PcChannel::Status::Error);
    CHECK_FALSE(pc.seal(FrameType::Ping, 0, 0, {}).has_value());
  }
  {
    Id other_phone = f.phone;
    other_phone[3] ^= 1;
    PcChannel pc(testutil::crypto(), f.key, f.pc, f.pc_nonce, other_phone);
    PhoneHandshake phone(testutil::crypto(), f.key, f.phone, f.phone_nonce);
    Bytes ack;
    REQUIRE(phone.on_hello(pc.hello(), ack) == HandshakeError::None);
    pc.push(ack);
    CHECK(pc.error() == ChannelError::UnexpectedPhone);
  }
  {
    PcChannel pc(testutil::crypto(), f.key, f.pc, f.pc_nonce);
    PhoneHandshake phone(testutil::crypto(), f.key, f.phone, f.phone_nonce);
    Bytes ack;
    REQUIRE(phone.on_hello(pc.hello(), ack) == HandshakeError::None);
    FrameWriter w(testutil::crypto(), derive_session_keys(testutil::crypto(), f.key, f.pc_nonce, f.phone_nonce).send(Role::Phone));
    auto fr = *w.seal(FrameType::Video, 0, 1, Bytes(100, 3));
    fr.back() ^= 1;
    pc.push(cat(ack, fr));
    Frame got;
    CHECK(pc.next(got) == PcChannel::Status::Error);
    CHECK(pc.error() == ChannelError::BadFrame);
  }
  {
    PcChannel pc(testutil::crypto(), f.key, f.pc, f.pc_nonce);
    pc.push(Bytes(kHelloAckSize, 0xAA));  // garbage instead of a HELLO_ACK
    CHECK(pc.error() == ChannelError::BadHandshake);
  }
}
