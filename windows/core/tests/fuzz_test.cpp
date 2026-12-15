// Deterministic fuzz-style tests: random lengths, truncation, bit flips, garbage.
// The parser must never crash, hang, or accept an altered frame.
#include <doctest/doctest.h>

#include <algorithm>

#include "phonecam/core/frame.h"
#include "phonecam/core/handshake.h"
#include "test_util.h"

using namespace phonecam;

namespace {
struct Rng {  // xorshift64*, fixed seeds keep failures reproducible
  std::uint64_t s;
  explicit Rng(std::uint64_t seed) : s(seed) {}
  std::uint64_t next() {
    s ^= s >> 12;
    s ^= s << 25;
    s ^= s >> 27;
    return s * 2685821657736338717ull;
  }
  std::size_t below(std::size_t n) { return static_cast<std::size_t>(next() % n); }
};

DirectionKeys test_keys() {
  DirectionKeys k;
  for (std::size_t i = 0; i < 32; ++i) k.key[i] = static_cast<std::uint8_t>(i * 3 + 1);
  k.iv = {1, 2, 3, 4};
  return k;
}

Bytes make_stream(Rng& rng, int count) {
  FrameWriter w(testutil::crypto(), test_keys());
  Bytes all;
  for (int i = 0; i < count; ++i) {
    Bytes body(rng.below(600));
    for (auto& b : body) b = static_cast<std::uint8_t>(rng.next());
    auto wire = w.seal(static_cast<FrameType>(1 + rng.below(5)), static_cast<std::uint8_t>(rng.below(4)),
                       static_cast<std::int64_t>(rng.next()), body);
    all.insert(all.end(), wire->begin(), wire->end());
  }
  return all;
}

// Feed in random-sized chunks; returns frames decoded before any error.
std::size_t feed(FrameReader& r, const Bytes& data, Rng& rng) {
  std::size_t frames = 0, off = 0;
  while (off < data.size()) {
    std::size_t n = std::min<std::size_t>(1 + rng.below(97), data.size() - off);
    r.push(ByteSpan(data).subspan(off, n));
    off += n;
    Frame f;
    FrameReader::Status s;
    while ((s = r.next(f)) == FrameReader::Status::Frame) ++frames;
    if (s == FrameReader::Status::Error) break;
  }
  return frames;
}
}  // namespace

TEST_CASE("random chunking decodes every frame") {
  Rng rng(1);
  for (int round = 0; round < 40; ++round) {
    const int count = 1 + static_cast<int>(rng.below(12));
    Bytes stream = make_stream(rng, count);
    FrameReader r(testutil::crypto(), test_keys());
    CHECK(feed(r, stream, rng) == static_cast<std::size_t>(count));
    CHECK(r.error() == FrameError::None);
  }
}

TEST_CASE("truncated streams never produce an error or a bogus frame") {
  Rng rng(2);
  Bytes stream = make_stream(rng, 6);
  for (std::size_t cut = 0; cut < stream.size(); cut += 1 + rng.below(40)) {
    FrameReader r(testutil::crypto(), test_keys());
    r.push(ByteSpan(stream).first(cut));
    Frame f;
    std::size_t n = 0;
    while (r.next(f) == FrameReader::Status::Frame) ++n;
    CHECK(r.error() == FrameError::None);
    CHECK(n <= 6);
  }
}

TEST_CASE("any single bit flip in a frame is rejected") {
  Rng rng(3);
  FrameWriter w(testutil::crypto(), test_keys());
  Bytes body(200, 0x5A);
  const Bytes wire = *w.seal(FrameType::Video, kFlagKeyframe, 1234, body);
  for (std::size_t byte = 0; byte < wire.size(); byte += 1 + rng.below(3)) {
    Bytes bad = wire;
    bad[byte] ^= static_cast<std::uint8_t>(1u << rng.below(8));
    FrameReader r(testutil::crypto(), test_keys());
    r.push(bad);
    Frame f;
    auto s = r.next(f);
    // A flip in the length field may only make us wait for more bytes; nothing may decode.
    CHECK(s != FrameReader::Status::Frame);
    if (byte >= kLengthFieldSize) CHECK(s == FrameReader::Status::Error);
  }
}

TEST_CASE("random length fields") {
  Rng rng(4);
  for (int i = 0; i < 2000; ++i) {
    Bytes data(4 + rng.below(80));
    for (auto& b : data) b = static_cast<std::uint8_t>(rng.next());
    FrameReader r(testutil::crypto(), test_keys());
    r.push(data);
    Frame f;
    auto s = r.next(f);
    CHECK(s != FrameReader::Status::Frame);
    CHECK(r.buffered() <= data.size());
  }
}

TEST_CASE("pure garbage streams are rejected without crashing") {
  Rng rng(5);
  for (int i = 0; i < 300; ++i) {
    Bytes data(rng.below(3000));
    for (auto& b : data) b = static_cast<std::uint8_t>(rng.next());
    FrameReader r(testutil::crypto(), test_keys());
    CHECK(feed(r, data, rng) == 0);
  }
}

TEST_CASE("random handshake messages are rejected") {
  Rng rng(6);
  PairKey key{};
  key.fill(7);
  Id id{};
  Nonce nonce{};
  for (int i = 0; i < 500; ++i) {
    Bytes data(rng.below(120));
    for (auto& b : data) b = static_cast<std::uint8_t>(rng.next());
    if (i % 3 == 0 && data.size() >= 6) {  // valid preamble, random rest
      std::copy_n("PCAM", 4, data.begin());
      data[4] = 1;
      data[5] = 0;
    }
    PhoneHandshake ph(testutil::crypto(), key, id, nonce);
    Bytes out;
    ph.on_hello(data, out);
    CHECK_FALSE(ph.complete());
    ph.on_auth(data);
    CHECK_FALSE(ph.complete());
    PcHandshake pc(testutil::crypto(), key, id, nonce);
    Bytes auth;
    CHECK(pc.on_hello_ack(data, auth) != HandshakeError::None);
    CHECK_FALSE(pc.complete());
  }
}
