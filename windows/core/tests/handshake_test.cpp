#include <doctest/doctest.h>

#include "phonecam/core/handshake.h"
#include "test_util.h"

using namespace phonecam;
using testutil::unhex;
using testutil::unhex_array;

namespace {
struct Vec {
  nlohmann::json j = testutil::load("handshake.json");
  PairKey key = unhex_array<32>(j["pair_key"]);
  Id pc_id = unhex_array<16>(j["pc_id"]);
  Id phone_id = unhex_array<16>(j["phone_id"]);
  Nonce pc_nonce = unhex_array<32>(j["pc_nonce"]);
  Nonce phone_nonce = unhex_array<32>(j["phone_nonce"]);
  Bytes bad(const char* name) const { return unhex(j["bad"][name]); }
};

void check_keys(const SessionKeys& k, const nlohmann::json& j) {
  CHECK(Bytes(k.p2c.key.begin(), k.p2c.key.end()) == unhex(j["keys"]["k_p2c"]));
  CHECK(Bytes(k.c2p.key.begin(), k.c2p.key.end()) == unhex(j["keys"]["k_c2p"]));
  CHECK(Bytes(k.p2c.iv.begin(), k.p2c.iv.end()) == unhex(j["keys"]["iv_p2c"]));
  CHECK(Bytes(k.c2p.iv.begin(), k.c2p.iv.end()) == unhex(j["keys"]["iv_c2p"]));
}
}  // namespace

TEST_CASE("PC handshake reproduces the transcript") {
  Vec v;
  PcHandshake pc(testutil::crypto(), v.key, v.pc_id, v.pc_nonce);
  CHECK(pc.hello() == unhex(v.j["hello"]));
  Bytes auth;
  REQUIRE(pc.on_hello_ack(unhex(v.j["hello_ack"]), auth) == HandshakeError::None);
  CHECK(auth == unhex(v.j["auth"]));
  CHECK(pc.complete());
  CHECK(pc.phone_id() == v.phone_id);
  check_keys(pc.keys(), v.j);
}

TEST_CASE("phone handshake reproduces the transcript") {
  Vec v;
  PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce, v.pc_id);
  Bytes ack;
  REQUIRE(ph.on_hello(unhex(v.j["hello"]), ack) == HandshakeError::None);
  CHECK(ack == unhex(v.j["hello_ack"]));
  CHECK_FALSE(ph.complete());
  REQUIRE(ph.on_auth(unhex(v.j["auth"])) == HandshakeError::None);
  CHECK(ph.complete());
  CHECK(ph.pc_id() == v.pc_id);
  check_keys(ph.keys(), v.j);
}

TEST_CASE("role key selection") {
  Vec v;
  PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce);
  Bytes ack;
  REQUIRE(ph.on_hello(unhex(v.j["hello"]), ack) == HandshakeError::None);
  REQUIRE(ph.on_auth(unhex(v.j["auth"])) == HandshakeError::None);
  CHECK(ph.keys().send(Role::Phone).key == ph.keys().p2c.key);
  CHECK(ph.keys().recv(Role::Phone).key == ph.keys().c2p.key);
  CHECK(ph.keys().send(Role::Pc).key == ph.keys().c2p.key);
}

TEST_CASE("phone rejects bad HELLO") {
  Vec v;
  auto run = [&](const Bytes& msg, std::optional<Id> expect = std::nullopt) {
    PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce, expect);
    Bytes ack;
    return ph.on_hello(msg, ack);
  };
  CHECK(run(v.bad("hello_bad_magic")) == HandshakeError::BadMagic);
  CHECK(run(v.bad("hello_bad_version")) == HandshakeError::BadVersion);
  CHECK(run(v.bad("hello_truncated")) == HandshakeError::BadLength);
  CHECK(run({}) == HandshakeError::BadLength);
  Id other = v.pc_id;
  other[0] ^= 1;
  CHECK(run(unhex(v.j["hello"]), other) == HandshakeError::UnexpectedPeer);
}

TEST_CASE("phone rejects bad AUTH and wrong order") {
  Vec v;
  auto start = [&](PhoneHandshake& ph) {
    Bytes ack;
    REQUIRE(ph.on_hello(unhex(v.j["hello"]), ack) == HandshakeError::None);
  };
  {
    PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce);
    start(ph);
    CHECK(ph.on_auth(v.bad("auth_bad_mac")) == HandshakeError::BadMac);
    CHECK_FALSE(ph.complete());
    CHECK(ph.on_auth(unhex(v.j["auth"])) == HandshakeError::WrongState);  // failed is final
  }
  {
    PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce);
    start(ph);
    CHECK(ph.on_auth(v.bad("auth_truncated")) == HandshakeError::BadLength);
  }
  {
    PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce);
    CHECK(ph.on_auth(unhex(v.j["auth"])) == HandshakeError::WrongState);  // AUTH before HELLO
  }
  {
    PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce);
    start(ph);
    Bytes ack;
    CHECK(ph.on_hello(unhex(v.j["hello"]), ack) == HandshakeError::WrongState);
  }
}

TEST_CASE("PC rejects bad HELLO_ACK") {
  Vec v;
  auto run = [&](const Bytes& msg) {
    PcHandshake pc(testutil::crypto(), v.key, v.pc_id, v.pc_nonce);
    Bytes auth;
    auto e = pc.on_hello_ack(msg, auth);
    CHECK_FALSE(pc.complete());
    return e;
  };
  CHECK(run(v.bad("ack_bad_mac")) == HandshakeError::BadMac);
  CHECK(run(v.bad("ack_bad_magic")) == HandshakeError::BadMagic);
  CHECK(run(v.bad("ack_bad_version")) == HandshakeError::BadVersion);
  CHECK(run(v.bad("ack_truncated")) == HandshakeError::BadLength);
}

TEST_CASE("a phone with the wrong pairing key is rejected by the PC") {
  Vec v;
  PairKey other = v.key;
  other[5] ^= 0x80;
  PhoneHandshake ph(testutil::crypto(), other, v.phone_id, v.phone_nonce);
  Bytes ack;
  REQUIRE(ph.on_hello(unhex(v.j["hello"]), ack) == HandshakeError::None);
  PcHandshake pc(testutil::crypto(), v.key, v.pc_id, v.pc_nonce);
  Bytes auth;
  CHECK(pc.on_hello_ack(ack, auth) == HandshakeError::BadMac);
}

TEST_CASE("end to end: PC and phone derive matching keys and exchange frames") {
  Vec v;
  PcHandshake pc(testutil::crypto(), v.key, v.pc_id, v.pc_nonce);
  PhoneHandshake ph(testutil::crypto(), v.key, v.phone_id, v.phone_nonce, v.pc_id);
  Bytes ack, auth;
  REQUIRE(ph.on_hello(pc.hello(), ack) == HandshakeError::None);
  REQUIRE(pc.on_hello_ack(ack, auth) == HandshakeError::None);
  REQUIRE(ph.on_auth(auth) == HandshakeError::None);
  FrameWriter w(testutil::crypto(), ph.keys().send(Role::Phone));
  FrameReader r(testutil::crypto(), pc.keys().recv(Role::Pc));
  Bytes body{9, 8, 7};
  auto wire = w.seal(FrameType::Video, kFlagKeyframe, 42, body);
  REQUIRE(wire);
  r.push(*wire);
  Frame f;
  REQUIRE(r.next(f) == FrameReader::Status::Frame);
  CHECK(f.body == body);
  CHECK(f.pts_us == 42);
}
