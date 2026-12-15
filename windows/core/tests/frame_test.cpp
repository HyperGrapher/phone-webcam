#include <doctest/doctest.h>

#include "phonecam/core/frame.h"
#include "phonecam/core/handshake.h"
#include "test_util.h"

using namespace phonecam;
using testutil::unhex;

namespace {
struct Vec {
  nlohmann::json j = testutil::load("frames.json");
  DirectionKeys keys = [&] {
    DirectionKeys k;
    k.key = testutil::unhex_array<32>(j["key"]);
    k.iv = testutil::unhex_array<4>(j["iv"]);
    return k;
  }();
};

FrameError first_error(const Vec& v, const Bytes& wire) {
  FrameReader r(testutil::crypto(), v.keys);
  r.push(wire);
  Frame f;
  auto s = r.next(f);
  CHECK(s == FrameReader::Status::Error);
  CHECK(r.next(f) == FrameReader::Status::Error);  // sticky
  return r.error();
}
}  // namespace

TEST_CASE("writer output matches the vectors byte for byte") {
  Vec v;
  FrameWriter w(testutil::crypto(), v.keys);
  for (auto& f : v.j["frames"]) {
    auto wire = w.seal(static_cast<FrameType>(f["type"].get<int>()), f["flags"], f["pts_us"],
                       unhex(f["body"]));
    REQUIRE(wire);
    CHECK(*wire == unhex(f["wire"]));
  }
}

TEST_CASE("reader decodes the vectors, whole and one byte at a time") {
  Vec v;
  const Bytes stream = unhex(v.j["stream"]);
  for (std::size_t chunk : {stream.size(), std::size_t{1}, std::size_t{7}}) {
    FrameReader r(testutil::crypto(), v.keys);
    std::size_t idx = 0;
    for (std::size_t off = 0; off < stream.size(); off += chunk) {
      r.push(ByteSpan(stream).subspan(off, std::min(chunk, stream.size() - off)));
      Frame f;
      while (r.next(f) == FrameReader::Status::Frame) {
        auto& want = v.j["frames"][idx++];
        CHECK(static_cast<int>(f.type) == want["type"].get<int>());
        CHECK(f.flags == want["flags"].get<int>());
        CHECK(f.seq == want["seq"].get<std::uint64_t>());
        CHECK(f.pts_us == want["pts_us"].get<std::int64_t>());
        CHECK(f.body == unhex(want["body"]));
      }
    }
    CHECK(idx == v.j["frames"].size());
    CHECK(r.error() == FrameError::None);
    CHECK(r.buffered() == 0);
  }
}

TEST_CASE("reader rejects malformed frames") {
  Vec v;
  auto bad = [&](const char* n) { return unhex(v.j["bad"][n]); };
  CHECK(first_error(v, bad("tampered_tag")) == FrameError::AuthFailed);
  CHECK(first_error(v, bad("wrong_key")) == FrameError::AuthFailed);
  CHECK(first_error(v, bad("wrong_seq_first")) == FrameError::BadSeq);
  CHECK(first_error(v, bad("bad_type_0")) == FrameError::BadType);
  CHECK(first_error(v, bad("bad_type_6")) == FrameError::BadType);
  CHECK(first_error(v, bad("reserved_nonzero")) == FrameError::BadReserved);
  CHECK(first_error(v, bad("too_large_length")) == FrameError::TooLarge);
  CHECK(first_error(v, bad("length_too_small")) == FrameError::TooSmall);
  CHECK(first_error(v, bad("length_zero")) == FrameError::TooSmall);
}

TEST_CASE("an oversized length is rejected from the 4 length bytes alone") {
  Vec v;
  FrameReader r(testutil::crypto(), v.keys);
  r.push(ByteSpan(unhex(v.j["bad"]["too_large_length"])).first(4));
  Frame f;
  CHECK(r.next(f) == FrameReader::Status::Error);
  CHECK(r.error() == FrameError::TooLarge);
}

TEST_CASE("the maximum legal length waits for more data") {
  Vec v;
  FrameReader r(testutil::crypto(), v.keys);
  r.push(unhex(v.j["bad"]["length_max_ok_prefix"]));
  Frame f;
  CHECK(r.next(f) == FrameReader::Status::NeedMore);
  CHECK(r.error() == FrameError::None);
}

TEST_CASE("a replayed or reordered frame is rejected") {
  Vec v;
  FrameReader r(testutil::crypto(), v.keys);
  const Bytes f0 = unhex(v.j["frames"][0]["wire"]);
  r.push(f0);
  Frame f;
  REQUIRE(r.next(f) == FrameReader::Status::Frame);
  r.push(f0);  // replay seq 0
  CHECK(r.next(f) == FrameReader::Status::Error);
  CHECK(r.error() == FrameError::BadSeq);
}

TEST_CASE("writer enforces the size limit and keeps sequence on failure") {
  Vec v;
  FrameWriter w(testutil::crypto(), v.keys);
  Bytes too_big(kMaxFrameLength);  // + header/pts/tag exceeds the limit
  CHECK_FALSE(w.seal(FrameType::Video, 0, 0, too_big));
  CHECK(w.next_seq() == 0);
  // largest body that fits round-trips
  Bytes largest(kMaxFrameLength - kFrameHeaderSize - kPtsSize - kGcmTagSize, 0xAB);
  auto wire = w.seal(FrameType::Video, 0, 7, largest);
  REQUIRE(wire);
  CHECK(w.next_seq() == 1);
  FrameReader r(testutil::crypto(), v.keys);
  r.push(*wire);
  Frame f;
  REQUIRE(r.next(f) == FrameReader::Status::Frame);
  CHECK(f.body.size() == largest.size());
}

TEST_CASE("empty body frames round trip") {
  Vec v;
  FrameWriter w(testutil::crypto(), v.keys);
  FrameReader r(testutil::crypto(), v.keys);
  for (int i = 0; i < 3; ++i) {
    auto wire = w.seal(FrameType::Ping, 0, -i, {});
    REQUIRE(wire);
    r.push(*wire);
    Frame f;
    REQUIRE(r.next(f) == FrameReader::Status::Frame);
    CHECK(f.body.empty());
    CHECK(f.pts_us == -i);
  }
}
