// SPDX-License-Identifier: MIT
#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace phonecam {

/// The phone's first control frame (debug plaintext mode: {"t":"caps",...}).
struct PhoneCaps {
  int version = 0;
  bool has_video = true;  // false for a voice-only stream: no picture will come, width/height are 0
  std::string camera;
  int width = 0;
  int height = 0;
  int fps = 0;
  int bitrate = 0;
  bool has_audio = false;
  int audio_rate = 0;
  int audio_channels = 0;
  int audio_samples = 0;
};

/// The only audio format the PC plays: 48 kHz mono. True for a stream without audio.
bool audio_format_supported(const PhoneCaps& caps);

/// Returns nullopt if the text is not a valid caps object (never throws).
std::optional<PhoneCaps> parse_caps(std::string_view json);

/// JSON text for simple control messages the PC sends.
std::string make_control(std::string_view type);

}  // namespace phonecam
