#include <doctest/doctest.h>

#include <random>

#include "phonecam/core/plain_frame.h"
#include "test_util.h"

using namespace phonecam;

TEST_CASE("plain frames round trip and match the documented layout") {
  PlainFrameWriter w;
  const Bytes body = {1, 2, 3};
  auto wire = w.seal(FrameType::Video, kFlagKeyframe | kFlagConfig, 0x0102030405060708, body);
  REQUIRE(wire);
  // length = 12 + 8 + 3 = 23, type 1, flags 3, reserved 0, seq 0, pts, body
  const Bytes expect = testutil::unhex(
      "17000000" "0103" "0000" "0000000000000000" "0807060504030201" "010203");
  CHECK(*wire == expect);

  PlainFrameReader r;
  r.push(*wire);
  Frame f;
  REQUIRE(r.next(f) == PlainFrameReader::Status::Frame);
  CHECK(f.type == FrameType::Video);
  CHECK(f.flags == 3);
  CHECK(f.pts_us == 0x0102030405060708);
  CHECK(f.body == body);
  CHECK(r.next(f) == PlainFrameReader::Status::NeedMore);
}

TEST_CASE("plain reader copes with arbitrary chunking") {
  PlainFrameWriter w;
  Bytes all;
  for (int i = 0; i < 50; ++i) {
    Bytes body(static_cast<std::size_t>(i * 7), static_cast<std::uint8_t>(i));
    auto s = w.seal(i % 2 ? FrameType::Audio : FrameType::Video, 0, i * 1000, body);
    all.insert(all.end(), s->begin(), s->end());
  }
  std::mt19937 rng(7);
  PlainFrameReader r;
  int got = 0;
  for (std::size_t pos = 0; pos < all.size();) {
    const std::size_t n = std::min<std::size_t>(1 + rng() % 40, all.size() - pos);
    r.push(ByteSpan(all.data() + pos, n));
    pos += n;
    Frame f;
    while (r.next(f) == PlainFrameReader::Status::Frame) {
      CHECK(f.pts_us == got * 1000);
      CHECK(f.body.size() == static_cast<std::size_t>(got * 7));
      ++got;
    }
  }
  CHECK(got == 50);
}

TEST_CASE("plain reader rejects bad input and stays failed") {
  auto first_error = [](const Bytes& wire) {
    PlainFrameReader r;
    r.push(wire);
    Frame f;
    CHECK(r.next(f) == PlainFrameReader::Status::Error);
    CHECK(r.next(f) == PlainFrameReader::Status::Error);
    return r.error();
  };
  CHECK(first_error(testutil::unhex("ffffff7f")) == FrameError::TooLarge);
  CHECK(first_error(testutil::unhex("0a000000")) == FrameError::TooSmall);
  Bytes bad_type = testutil::unhex("14000000" "0900" "0000" "0000000000000000" "0000000000000000");
  CHECK(first_error(bad_type) == FrameError::BadType);
  Bytes bad_res = testutil::unhex("14000000" "0100" "0100" "0000000000000000" "0000000000000000");
  CHECK(first_error(bad_res) == FrameError::BadReserved);
  Bytes bad_seq = testutil::unhex("14000000" "0100" "0000" "0500000000000000" "0000000000000000");
  CHECK(first_error(bad_seq) == FrameError::BadSeq);
}

TEST_CASE("plain reader survives random garbage without crashing") {
  std::mt19937 rng(99);
  for (int round = 0; round < 200; ++round) {
    PlainFrameReader r;
    Bytes junk(static_cast<std::size_t>(rng() % 300));
    for (auto& b : junk) b = static_cast<std::uint8_t>(rng());
    r.push(junk);
    Frame f;
    for (int i = 0; i < 5 && r.next(f) == PlainFrameReader::Status::Frame;) ++i;
  }
}
