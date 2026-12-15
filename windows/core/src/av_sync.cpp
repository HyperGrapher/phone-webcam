// SPDX-License-Identifier: MIT
#include "phonecam/core/av_sync.h"

#include <algorithm>
#include <cmath>

namespace phonecam {
namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}
bool contains(const std::string& hay, const char* needle) { return lower(hay).find(needle) != std::string::npos; }

}  // namespace

int audio_target_ms(double video_path_ms, int user_offset_ms) {
  const double raw = video_path_ms + kCameraHandOffMs + kPhoneVideoExtraLatencyMs - kAudioOutputPathMs + user_offset_ms;
  return std::clamp(static_cast<int>(std::lround(raw)), kMinAudioTargetMs, kMaxAudioTargetMs);
}

MicSetupResult classify_mic_setup(const std::vector<std::string>& render_names,
                                  const std::vector<std::string>& capture_names) {
  MicSetupResult r;
  for (const auto& n : render_names) {
    if (contains(n, "cable input")) { r.render_name = n; break; }
  }
  if (r.render_name.empty()) return r;  // without the playback side nothing can be written

  // Already renamed? Then the recording endpoint starts with "PhoneMic Output".
  for (const auto& n : capture_names) {
    if (lower(n).rfind("phonemic output", 0) == 0) {
      r.state = MicSetup::Ready;
      r.capture_name = n;
      return r;
    }
  }
  // Not renamed yet: the original VB-CABLE recording endpoint is "CABLE Output (VB-Audio Virtual Cable)".
  for (const auto& n : capture_names) {
    if (contains(n, "cable output")) { r.capture_name = n; break; }
  }
  r.state = r.capture_name.empty() ? MicSetup::CableMissing : MicSetup::NeedsRename;
  if (r.state == MicSetup::CableMissing) r.render_name.clear();
  return r;
}

}  // namespace phonecam
