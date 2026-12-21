// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include <vector>

#include "phonecam/core/audio_jitter.h"

using namespace phonecam;

namespace {
void push_block(AudioJitterBuffer& b, std::int16_t value, std::size_t n = 480) {
  std::vector<std::int16_t> v(n, value);
  b.push(v.data(), v.size());
}
}  // namespace

TEST_CASE("jitter buffer holds output until the target is queued") {
  AudioJitterBuffer b;
  b.set_target_ms(40);
  std::vector<std::int16_t> out(480, 7);
  push_block(b, 100);  // 10 ms
  CHECK(b.pull(out.data(), out.size()) == 0);
  CHECK(out[0] == 0);  // silence while priming
  for (int i = 0; i < 3; ++i) push_block(b, 100);  // now 40 ms
  CHECK(b.pull(out.data(), out.size()) == 480);
  CHECK(out[0] == 100);
  CHECK(b.stats().primed);
}

TEST_CASE("underrun inserts silence once and re-primes") {
  AudioJitterBuffer b;
  b.set_target_ms(20);
  for (int i = 0; i < 2; ++i) push_block(b, 5);
  std::vector<std::int16_t> out(960);
  CHECK(b.pull(out.data(), 960) == 960);
  // empty now: wants 480, has none
  CHECK(b.pull(out.data(), 480) == 0);
  CHECK(b.stats().underruns == 1);
  CHECK_FALSE(b.stats().primed);
  push_block(b, 9);  // only 10 ms, target 20: still silent
  CHECK(b.pull(out.data(), 480) == 0);
  push_block(b, 9);
  CHECK(b.pull(out.data(), 480) == 480);
  CHECK(out[10] == 9);
}

TEST_CASE("partial data is delivered, the rest is silence") {
  AudioJitterBuffer b;
  b.set_target_ms(20);
  push_block(b, 3, 960);
  std::vector<std::int16_t> out(1200, 1);
  CHECK(b.pull(out.data(), 1200) == 960);
  CHECK(out[959] == 3);
  CHECK(out[960] == 0);
  CHECK(b.stats().underruns == 1);
}

TEST_CASE("excess delay is trimmed back to the target") {
  AudioJitterBuffer b;
  b.set_target_ms(40);
  for (int i = 0; i < 4; ++i) push_block(b, 1);
  std::vector<std::int16_t> out(480);
  b.pull(out.data(), 480);  // primed; 30 ms left
  for (int i = 0; i < 30; ++i) push_block(b, 2);  // burst: 330 ms queued
  b.pull(out.data(), 480);
  CHECK(b.stats().drops == 1);
  CHECK(b.stats().fill_ms <= 41);
  CHECK(b.stats().fill_ms >= 39);
}

TEST_CASE("target is clamped, reset empties, queue is bounded") {
  AudioJitterBuffer b;
  b.set_target_ms(5);
  CHECK(b.stats().target_ms == 20);
  b.set_target_ms(5000);
  CHECK(b.stats().target_ms == 400);
  for (int i = 0; i < 200; ++i) push_block(b, 1);  // 2 s
  CHECK(b.stats().fill_ms <= 1000.5);
  CHECK(b.stats().drops >= 1);
  b.reset();
  CHECK(b.stats().fill_ms == 0);
}

namespace {
// Runs the buffer with 10 ms pulls while the phone delivers `rate` samples per device sample.
void run(AudioJitterBuffer& b, int blocks, double rate, double& owed) {
  std::vector<std::int16_t> out(480);
  for (int i = 0; i < blocks; ++i) {
    owed += 480 * rate;
    const auto n = static_cast<std::size_t>(owed);
    owed -= static_cast<double>(n);
    push_block(b, 1000, n);
    b.pull(out.data(), out.size());
  }
}
}  // namespace

TEST_CASE("fill follows a target that changes mid-stream") {
  AudioJitterBuffer b;
  b.set_target_ms(60);
  double owed = 0;
  for (int i = 0; i < 5; ++i) push_block(b, 1000);  // the first run() block makes it 60 ms
  run(b, 100, 1.0, owed);
  const auto held = [&] { return b.stats().fill_ms + 10; };  // fill is read after the pull
  CHECK(held() == doctest::Approx(60).epsilon(0.1));
  b.set_target_ms(150);
  run(b, 200, 1.0, owed);  // 2 s
  CHECK(held() == doctest::Approx(150).epsilon(0.07));
  b.set_target_ms(30);
  run(b, 200, 1.0, owed);
  CHECK(held() == doctest::Approx(30).epsilon(0.2));
  CHECK(b.stats().underruns == 0);
}

TEST_CASE("a phone clock 0.05 % off causes neither gaps nor trims in ten minutes") {
  for (double rate : {1.0005, 0.9995}) {
    AudioJitterBuffer b;
    b.set_target_ms(60);
    double owed = 0;
    for (int i = 0; i < 5; ++i) push_block(b, 1000);  // the first run() block makes it 60 ms
    run(b, 60'000, rate, owed);
    CHECK(b.stats().underruns == 0);
    CHECK(b.stats().drops == 0);
    CHECK(b.stats().fill_ms + 10 == doctest::Approx(60).epsilon(0.15));
  }
}
