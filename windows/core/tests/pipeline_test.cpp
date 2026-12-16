#include <doctest/doctest.h>

#include <array>

#include "phonecam/core/au_queue.h"
#include "phonecam/core/caps.h"
#include "phonecam/core/clock_sync.h"
#include "phonecam/core/nv12.h"
#include "phonecam/core/stats.h"

using namespace phonecam;

TEST_CASE("clock sync recovers a known offset and rtt") {
  ClockSync c;
  CHECK_FALSE(c.ready());
  // Phone clock is PC clock + 5 s; 10 ms symmetric round trip.
  for (int i = 0; i < 30; ++i) {
    const std::int64_t t0 = 1'000'000 + i * 1'000'000;
    c.add_sample(t0, t0 + 10'000, t0 + 5'000 + 5'000'000);
  }
  CHECK(c.ready());
  CHECK(c.offset_us() == 5'000'000);
  CHECK(c.rtt_us() == 10'000);
  CHECK(c.to_pc_us(7'000'000) == 2'000'000);
}

TEST_CASE("clock sync ignores slow outliers and backwards samples") {
  ClockSync c;
  for (int i = 0; i < 10; ++i) c.add_sample(i * 1000, i * 1000 + 10'000, i * 1000 + 5'000 + 100);
  // One reply stuck behind video for 300 ms would bias a plain median of two samples.
  c.add_sample(0, 300'000, 150'000 + 100 + 250'000);
  c.add_sample(500, 100, 0);  // backwards: ignored
  CHECK(c.offset_us() == 100);
}

TEST_CASE("rate meter reports fps and bitrate over a sliding window") {
  RateMeter m;
  for (int i = 0; i < 60; ++i) m.add(i * 33'333, 12'500);  // ~30 fps, 3 Mbit/s
  const std::int64_t now = 59 * 33'333;
  CHECK(m.per_second(now) == doctest::Approx(30).epsilon(0.05));
  CHECK(m.bits_per_second(now) == doctest::Approx(3'000'000).epsilon(0.05));
  CHECK(m.per_second(now + 5'000'000) == 0.0);
}

TEST_CASE("window stat average and maximum") {
  WindowStat s;
  s.add(0, 10);
  s.add(100'000, 30);
  s.add(200'000, 20);
  CHECK(s.average(300'000) == doctest::Approx(20));
  CHECK(s.maximum(300'000) == 30);
  CHECK(s.maximum(2'000'000) == 0);
}

namespace {
AccessUnit au(bool key, std::int64_t pts = 0) {
  AccessUnit a;
  a.keyframe = key;
  a.pts_us = pts;
  a.data = {1, 2, 3};
  return a;
}
}  // namespace

TEST_CASE("au queue waits for a keyframe at the start") {
  AuQueue q;
  CHECK(q.waiting_for_keyframe());
  q.push(au(false));
  CHECK(q.size() == 0);
  q.push(au(true));
  q.push(au(false));
  CHECK(q.size() == 2);
  AccessUnit out;
  REQUIRE(q.pop(out));
  CHECK(out.keyframe);
}

TEST_CASE("au queue drops everything when the decoder falls behind") {
  AuQueue q(3);
  q.push(au(true));
  CHECK_FALSE(q.push(au(false)));
  CHECK_FALSE(q.push(au(false)));
  CHECK(q.size() == 3);
  CHECK(q.push(au(false)));  // fourth exceeds depth: dropped, caller must ask for a keyframe
  CHECK(q.size() == 0);
  CHECK(q.waiting_for_keyframe());
  CHECK_FALSE(q.push(au(false)));  // still waiting
  CHECK(q.size() == 0);
  q.push(au(true, 42));
  AccessUnit out;
  REQUIRE(q.pop(out));
  CHECK(out.pts_us == 42);
}

TEST_CASE("au queue keeps only a newly arrived keyframe when behind") {
  AuQueue q(2);
  q.push(au(true));
  q.push(au(false));
  CHECK_FALSE(q.push(au(true, 9)));
  CHECK(q.size() == 1);
  AccessUnit out;
  REQUIRE(q.pop(out));
  CHECK(out.pts_us == 9);
  CHECK_FALSE(q.waiting_for_keyframe());
}

TEST_CASE("au queue require_keyframe flushes after a decoder error") {
  AuQueue q;
  q.push(au(true));
  CHECK(q.require_keyframe());
  CHECK(q.size() == 0);
  CHECK_FALSE(q.require_keyframe());  // already waiting: no second request
}

TEST_CASE("nv12 conversion hits the reference colours") {
  // 2x2 block: black, white, mid grey, and neutral chroma.
  auto px = [](std::uint8_t y, std::uint8_t cb, std::uint8_t cr, int h) {
    std::uint8_t Y[4] = {y, y, y, y};
    std::uint8_t UV[2] = {cb, cr};
    std::uint8_t out[16];
    nv12_to_bgra(Y, 2, UV, 2, 2, h, out);
    return std::array<int, 3>{out[0], out[1], out[2]};
  };
  auto black = px(16, 128, 128, 2);
  auto white = px(235, 128, 128, 2);
  CHECK(black[0] == 0);
  CHECK(white[0] >= 254);
  // Pure red in BT.601 limited range: Y=81 Cb=90 Cr=240 -> approximately (R 255, G 0, B 0).
  auto red = px(81, 90, 240, 2);
  CHECK(red[2] >= 250);
  CHECK(red[1] <= 6);
  CHECK(red[0] <= 6);
}

TEST_CASE("caps: a voice-only stream has no picture size but must have audio") {
  const auto c = parse_caps(R"({"t":"caps","version":1,"video":false,"audio":{"rate":48000,"channels":1,"samples":480}})");
  REQUIRE(c);
  CHECK_FALSE(c->has_video);
  CHECK(c->has_audio);
  CHECK(c->width == 0);
  CHECK_FALSE(parse_caps(R"({"t":"caps","version":1,"video":false,"audio":null})"));
  const auto v = parse_caps(R"({"t":"caps","version":1,"width":1280,"height":720,"fps":30,"bitrate":1,"audio":null})");
  REQUIRE(v);
  CHECK(v->has_video);
}

TEST_CASE("caps parsing accepts the phone's message and rejects junk") {
  auto c = parse_caps(
      R"({"t":"caps","version":1,"debugPlaintext":true,"camera":"0","width":1920,"height":1080,)"
      R"("fps":30,"bitrate":6000000,"audio":{"rate":48000,"channels":1,"samples":480}})");
  REQUIRE(c);
  CHECK(c->width == 1920);
  CHECK(c->fps == 30);
  CHECK(c->has_audio);
  CHECK(c->audio_samples == 480);

  auto n = parse_caps(R"({"t":"caps","width":640,"height":480,"audio":null})");
  REQUIRE(n);
  CHECK_FALSE(n->has_audio);

  CHECK_FALSE(parse_caps("not json"));
  CHECK_FALSE(parse_caps(R"({"t":"config"})"));
  CHECK_FALSE(parse_caps(R"({"t":"caps","width":0,"height":10})"));
  CHECK_FALSE(parse_caps(R"({"t":"caps","width":99999,"height":10})"));
  CHECK(make_control("keyframe") == R"({"t":"keyframe"})");
}
