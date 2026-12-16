// SPDX-License-Identifier: MIT
#include "phonecam/core/audio_mixer.h"

#include <algorithm>
#include <cmath>

namespace phonecam {

const char* mic_mode_name(MicMode m) {
  switch (m) {
    case MicMode::PcSound: return "pc";
    case MicMode::Both: return "both";
    case MicMode::Phone: break;
  }
  return "phone";
}

MicMode mic_mode_from_name(const std::string& n) {
  if (n == "pc") return MicMode::PcSound;
  if (n == "both") return MicMode::Both;
  return MicMode::Phone;
}

void downmix_to_mono(const float* in, std::size_t frames, int channels, std::vector<float>& mono) {
  mono.resize(frames);
  if (channels <= 1) {
    for (std::size_t i = 0; i < frames; ++i) mono[i] = in[i];
    return;
  }
  const float inv = 1.0f / static_cast<float>(channels);
  for (std::size_t i = 0; i < frames; ++i) {
    float sum = 0;
    for (int c = 0; c < channels; ++c) sum += in[i * static_cast<std::size_t>(channels) + static_cast<std::size_t>(c)];
    mono[i] = sum * inv;
  }
}

LinearResampler::LinearResampler(int in_rate, int out_rate)
    : step_(static_cast<double>(in_rate) / static_cast<double>(out_rate)) {}

void LinearResampler::reset() {
  pos_ = 0;
  prev_ = 0;
  have_prev_ = false;
}

// Output sample k sits at input position pos_; the interpolation uses the sample before and after it.
// Index -1 means the last sample of the previous chunk.
void LinearResampler::process(const float* in, std::size_t n, std::vector<float>& out) {
  if (n == 0) return;
  if (!have_prev_) {
    prev_ = in[0];
    have_prev_ = true;
  }
  const auto at = [&](long long i) { return i < 0 ? prev_ : in[i]; };
  while (pos_ < static_cast<double>(n) - 1.0 + 1e-9) {
    const double p = pos_;
    const long long i0 = static_cast<long long>(std::floor(p));
    const double frac = p - static_cast<double>(i0);
    const float a = at(i0), b = at(std::min<long long>(i0 + 1, static_cast<long long>(n) - 1));
    out.push_back(static_cast<float>(a + (b - a) * frac));
    pos_ += step_;
  }
  // Carry: the next chunk's index 0 is this chunk's index n, and index -1 is our last sample.
  pos_ -= static_cast<double>(n);
  prev_ = in[n - 1];
}

float soft_limit(float x) {
  const float knee = 0.8f;
  const float a = std::fabs(x);
  if (a <= knee) return x;
  const float y = knee + (1.0f - knee) * std::tanh((a - knee) / (1.0f - knee));
  return x < 0 ? -y : y;
}

void LevelMeter::update(float block_peak, std::size_t block_samples, int rate) {
  // Fast attack, release of about 20 dB per second.
  const float decay = std::pow(10.0f, -20.0f / 20.0f * (static_cast<float>(block_samples) / static_cast<float>(rate)));
  float cur = level_ * decay;
  if (block_peak > cur) cur = block_peak;
  level_ = cur;
}

float level_to_bar(float linear) {
  if (linear <= 0.001f) return 0;
  const float db = 20.0f * std::log10(linear);
  return std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
}

bool is_vb_cable_name(const std::string& name) {
  std::string l = name;
  for (char& c : l) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return l.find("cable") != std::string::npos || l.find("vb-audio") != std::string::npos;
}

AudioMixer::AudioMixer(AudioJitterBuffer& phone, int rate) : phone_(phone), rate_(rate) {}

void AudioMixer::set(const MixerSettings& s) {
  std::lock_guard<std::mutex> lk(mu_);
  settings_ = s;
  settings_.phone_gain_pct = std::clamp(s.phone_gain_pct, 0, 200);
  settings_.pc_gain_pct = std::clamp(s.pc_gain_pct, 0, 200);
  if (s.mode == MicMode::Phone) pc_.clear();
}

MixerSettings AudioMixer::settings() const {
  std::lock_guard<std::mutex> lk(mu_);
  return settings_;
}

void AudioMixer::push_pc(const float* samples, std::size_t n) {
  std::lock_guard<std::mutex> lk(mu_);
  if (settings_.mode == MicMode::Phone) return;
  pc_.insert(pc_.end(), samples, samples + n);
  const std::size_t max_samples = static_cast<std::size_t>(rate_) * 150 / 1000;  // 150 ms
  if (pc_.size() > max_samples) {
    const std::size_t keep = static_cast<std::size_t>(rate_) * 40 / 1000;  // fall back to 40 ms
    pc_dropped_ += pc_.size() - keep;
    pc_.erase(pc_.begin(), pc_.end() - static_cast<std::ptrdiff_t>(keep));
  }
}

void AudioMixer::reset_pc() {
  std::lock_guard<std::mutex> lk(mu_);
  pc_.clear();
}

void AudioMixer::pull(std::int16_t* out, std::size_t n) {
  scratch_.resize(n);
  phone_.pull(scratch_.data(), n);  // always drain

  MixerSettings s;
  std::vector<float> pc(n, 0.0f);
  {
    std::lock_guard<std::mutex> lk(mu_);
    s = settings_;
    const std::size_t take = std::min(n, pc_.size());
    for (std::size_t i = 0; i < take; ++i) pc[i] = pc_[i];
    pc_.erase(pc_.begin(), pc_.begin() + static_cast<std::ptrdiff_t>(take));
  }
  const bool use_phone = s.mode != MicMode::PcSound, use_pc = s.mode != MicMode::Phone;
  const float gp = static_cast<float>(s.phone_gain_pct) / 100.0f, gc = static_cast<float>(s.pc_gain_pct) / 100.0f;

  float peak_phone = 0, peak_pc = 0, peak_out = 0;
  bool limited = false;
  for (std::size_t i = 0; i < n; ++i) {
    const float p = static_cast<float>(scratch_[i]) / 32768.0f;
    peak_phone = std::max(peak_phone, std::fabs(p));
    peak_pc = std::max(peak_pc, std::fabs(pc[i]));
    float v = (use_phone ? p * gp : 0.0f) + (use_pc ? pc[i] * gc : 0.0f);
    if (s.mute) v = 0;
    if (std::fabs(v) > 0.8f) limited = true;
    v = soft_limit(v);
    peak_out = std::max(peak_out, std::fabs(v));
    out[i] = static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
  }
  phone_meter_.update(peak_phone, n, rate_);
  pc_meter_.update(peak_pc, n, rate_);
  out_meter_.update(peak_out, n, rate_);
  limiting_hold_ = limited ? 20 : std::max(0, limiting_hold_.load() - 1);  // about 200 ms of "limiting" indicator
}

MixerLevels AudioMixer::levels() const {
  MixerLevels l;
  l.phone = phone_meter_.level();
  l.pc = pc_meter_.level();
  l.out = out_meter_.level();
  l.limiting = limiting_hold_ > 0;
  std::lock_guard<std::mutex> lk(mu_);
  l.pc_dropped = pc_dropped_;
  return l;
}

}  // namespace phonecam
