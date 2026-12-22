// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

namespace phonecam {

/// Lip-sync estimate. Audio is held in the jitter buffer for as long as it takes the picture to reach
/// the camera consumer, so that both arrive together:
///
///   target = video path (decode + convert, measured) + camera hand-off + phone capture difference
///            - audio output path (device buffer + virtual cable) + user offset
///
/// The constants are estimates for a typical phone; the user's offset corrects the rest.
/// The result never goes below `kMinAudioTargetMs`, the least the jitter buffer can hold. A negative
/// user offset may go down to it, at the price of more gaps on a poor network.
inline constexpr int kMinAudioTargetMs = 20;
inline constexpr int kMaxAudioTargetMs = 400;
inline constexpr int kCameraHandOffMs = 33;       // one frame at 30 fps before an app sees the picture
inline constexpr int kPhoneVideoExtraLatencyMs = 40;  // camera pipeline + encoder beyond the audio capture
inline constexpr int kAudioOutputPathMs = 50;     // WASAPI buffer + VB-CABLE + the app's own capture buffer

int audio_target_ms(double video_path_ms, int user_offset_ms);

// ---- VB-CABLE detection (names come from the Windows audio endpoints) ----

enum class MicSetup {
  CableMissing,  // no VB-CABLE endpoints
  NeedsRename,   // installed, but the recording endpoint is not called "PhoneMic Output"
  Ready,
};

struct MicSetupResult {
  MicSetup state = MicSetup::CableMissing;
  std::string render_name;   // the "CABLE Input" playback endpoint we write to (empty if missing)
  std::string capture_name;  // the recording endpoint apps will pick (empty if missing)
};

/// render_names: playback endpoint friendly names; capture_names: recording endpoint friendly names.
MicSetupResult classify_mic_setup(const std::vector<std::string>& render_names,
                                  const std::vector<std::string>& capture_names);

}  // namespace phonecam
