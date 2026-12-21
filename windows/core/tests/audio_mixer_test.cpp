// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include <cmath>

#include "phonecam/core/audio_mixer.h"

using namespace phonecam;

namespace {
constexpr double kPi = 3.14159265358979323846;
std::vector<float> sine(double hz, int rate, std::size_t n, float amp) {
  std::vector<float> v(n);
  for (std::size_t i = 0; i < n; ++i) v[i] = amp * static_cast<float>(std::sin(2 * kPi * hz * static_cast<double>(i) / rate));
  return v;
}
}  // namespace

TEST_CASE("mode names round trip, unknown means phone") {
  for (MicMode m : {MicMode::Phone, MicMode::PcSound, MicMode::Both}) CHECK(mic_mode_from_name(mic_mode_name(m)) == m);
  CHECK(mic_mode_from_name("junk") == MicMode::Phone);
}

TEST_CASE("downmix averages channels") {
  const float st[] = {1.0f, 0.0f, 0.5f, 0.5f};
  std::vector<float> m;
  downmix_to_mono(st, 2, 2, m);
  REQUIRE(m.size() == 2);
  CHECK(m[0] == doctest::Approx(0.5f));
  CHECK(m[1] == doctest::Approx(0.5f));
}

TEST_CASE("resampler: output length follows the rate ratio") {
  for (int rate : {44100, 48000, 96000, 32000}) {
    LinearResampler r(rate, 48000);
    std::vector<float> out;
    const auto in = sine(440, rate, static_cast<std::size_t>(rate), 0.5f);  // one second
    r.process(in.data(), in.size(), out);
    CHECK(std::abs(static_cast<int>(out.size()) - 48000) <= 2);
  }
}

TEST_CASE("resampler: chunking does not change the result") {
  const auto in = sine(1000, 44100, 8820, 0.6f);
  LinearResampler a(44100, 48000), b(44100, 48000);
  std::vector<float> whole, parts;
  a.process(in.data(), in.size(), whole);
  std::size_t i = 0;
  const std::size_t sizes[] = {1, 7, 441, 3, 1000, 17};
  int k = 0;
  while (i < in.size()) {
    const std::size_t n = std::min(sizes[k++ % 6], in.size() - i);
    b.process(in.data() + i, n, parts);
    i += n;
  }
  REQUIRE(whole.size() == parts.size());
  for (std::size_t j = 0; j < whole.size(); ++j) CHECK(whole[j] == doctest::Approx(parts[j]).epsilon(1e-5));
}

TEST_CASE("resampler keeps a sine's amplitude and pitch roughly intact") {
  LinearResampler r(44100, 48000);
  std::vector<float> out;
  const auto in = sine(1000, 44100, 44100, 0.5f);
  r.process(in.data(), in.size(), out);
  float peak = 0;
  int crossings = 0;
  for (std::size_t i = 1; i < out.size(); ++i) {
    peak = std::max(peak, std::fabs(out[i]));
    if (out[i - 1] < 0 && out[i] >= 0) ++crossings;
  }
  CHECK(peak == doctest::Approx(0.5f).epsilon(0.03));
  CHECK(std::abs(crossings - 1000) <= 2);
}

TEST_CASE("soft limiter: transparent below the knee, bounded above") {
  CHECK(soft_limit(0.5f) == 0.5f);
  CHECK(soft_limit(-0.79f) == -0.79f);
  for (float x : {0.9f, 1.0f, 2.0f, 50.0f}) {
    CHECK(soft_limit(x) <= 1.0f);
    CHECK(soft_limit(x) > 0.8f);
    CHECK(soft_limit(-x) == -soft_limit(x));
  }
  CHECK(soft_limit(1.5f) > soft_limit(1.0f));  // still monotonic
}

TEST_CASE("meter: attack immediately, decay slowly; bar scale") {
  LevelMeter m;
  m.update(0.5f, 480);
  CHECK(m.level() == doctest::Approx(0.5f));
  for (int i = 0; i < 100; ++i) m.update(0.0f, 480);  // one second
  CHECK(m.level() < 0.1f);
  CHECK(m.level() > 0.04f);
  CHECK(level_to_bar(1.0f) == doctest::Approx(1.0f));
  CHECK(level_to_bar(0.0f) == 0.0f);
  CHECK(level_to_bar(0.1f) == doctest::Approx(2.0f / 3.0f));
}

TEST_CASE("VB-CABLE endpoints are never loopback candidates") {
  CHECK(is_vb_cable_name("CABLE Input (VB-Audio Virtual Cable)"));
  CHECK(is_vb_cable_name("cable output (vb-audio virtual cable)"));
  CHECK_FALSE(is_vb_cable_name("Speakers (Realtek High Definition Audio)"));
  CHECK_FALSE(is_vb_cable_name("Headphones (USB Audio)"));
}

TEST_CASE("mixer: modes, gains, mute") {
  AudioJitterBuffer jb;
  jb.set_target_ms(40);
  std::vector<std::int16_t> phone(480, 8192);  // 0.25
  std::vector<float> pc(480, 0.125f);
  AudioMixer mx(jb);
  auto run = [&](MixerSettings s) {
    mx.set(s);
    for (int i = 0; i < 10; ++i) jb.push(phone.data(), phone.size());
    for (int i = 0; i < 3; ++i) mx.push_pc(pc.data(), pc.size());  // more than the starting cushion
    std::vector<std::int16_t> out(480);
    mx.pull(out.data(), out.size());
    return out;
  };
  // Prime the jitter buffer with a few blocks first.
  for (int i = 0; i < 10; ++i) jb.push(phone.data(), phone.size());
  {
    MixerSettings s;
    s.mode = MicMode::Phone;
    const auto o = run(s);
    CHECK(o[100] == doctest::Approx(8192).epsilon(0.01));
  }
  {
    MixerSettings s;
    s.mode = MicMode::PcSound;
    const auto o = run(s);
    CHECK(o[100] == doctest::Approx(0.125 * 32767).epsilon(0.01));
  }
  {
    MixerSettings s;
    s.mode = MicMode::Both;
    s.phone_gain_pct = 100;
    s.pc_gain_pct = 200;
    const auto o = run(s);
    CHECK(o[100] == doctest::Approx((0.25 + 0.25) * 32767).epsilon(0.02));
  }
  {
    MixerSettings s;
    s.mode = MicMode::Both;
    s.mute = true;
    const auto o = run(s);
    CHECK(o[100] == 0);
  }
}

TEST_CASE("mixer: loud sum is limited, never wraps") {
  AudioJitterBuffer jb;
  jb.set_target_ms(40);
  std::vector<std::int16_t> phone(480, 30000);
  for (int i = 0; i < 10; ++i) jb.push(phone.data(), phone.size());
  AudioMixer mx(jb);
  MixerSettings s;
  s.mode = MicMode::Both;
  s.pc_gain_pct = 200;
  mx.set(s);
  std::vector<float> pc(1440, 0.9f);
  mx.push_pc(pc.data(), pc.size());
  std::vector<std::int16_t> out(480);
  mx.pull(out.data(), out.size());
  for (auto v : out) CHECK(v > 26000);  // loud and positive, not wrapped
  CHECK(mx.levels().limiting);
}

TEST_CASE("mixer: PC audio queue is bounded, phone mode ignores PC audio") {
  AudioJitterBuffer jb;
  AudioMixer mx(jb);
  MixerSettings s;
  s.mode = MicMode::PcSound;
  mx.set(s);
  std::vector<float> pc(48000, 0.1f);  // a full second at once
  mx.push_pc(pc.data(), pc.size());
  CHECK(mx.levels().pc_dropped > 0);
  const auto before = mx.levels().pc_dropped;
  s.mode = MicMode::Phone;
  mx.set(s);
  mx.push_pc(pc.data(), pc.size());
  CHECK(mx.levels().pc_dropped == before);  // ignored, not queued
}

TEST_CASE("mixer: PC sound starts with a cushion and follows a drifting capture clock") {
  AudioJitterBuffer jb;
  AudioMixer mx(jb);
  MixerSettings s;
  s.mode = MicMode::PcSound;
  mx.set(s);
  std::vector<float> in(481, 0.25f);
  std::vector<std::int16_t> out(480);
  mx.push_pc(in.data(), 480);
  mx.pull(out.data(), out.size());
  CHECK(out[0] == 0);  // 10 ms is less than the cushion
  double owed = 0;
  int gaps = 0;
  mx.push_pc(in.data(), 480);
  mx.push_pc(in.data(), 480);
  for (int i = 0; i < 60'000; ++i) {  // ten minutes
    owed += 480 * 0.0005;              // capture runs 0.05 % fast
    const auto extra = static_cast<std::size_t>(owed);
    owed -= static_cast<double>(extra);
    mx.push_pc(in.data(), 480 + std::min<std::size_t>(extra, 1));
    mx.pull(out.data(), out.size());
    if (out[0] == 0) ++gaps;
  }
  CHECK(gaps == 0);
  CHECK(mx.levels().pc_dropped == 0);
}
