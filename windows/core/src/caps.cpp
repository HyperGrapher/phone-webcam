// SPDX-License-Identifier: MIT
#include "phonecam/core/caps.h"

#include <nlohmann/json.hpp>

namespace phonecam {

bool audio_format_supported(const PhoneCaps& c) {
  return !c.has_audio || (c.audio_rate == 48000 && c.audio_channels == 1);
}

std::optional<PhoneCaps> parse_caps(std::string_view text) {
  try {
    const auto j = nlohmann::json::parse(text.begin(), text.end());
    if (!j.is_object() || j.value("t", std::string()) != "caps") return std::nullopt;
    PhoneCaps c;
    c.version = j.value("version", 0);
    c.camera = j.value("camera", std::string());
    c.width = j.value("width", 0);
    c.height = j.value("height", 0);
    c.fps = j.value("fps", 0);
    c.bitrate = j.value("bitrate", 0);
    if (j.contains("video") && j["video"].is_boolean() && !j["video"].get<bool>()) {
      c.has_video = false;  // voice only: it must really have audio, and no picture size is expected
      if (!(j.contains("audio") && j["audio"].is_object())) return std::nullopt;
    } else if (c.width <= 0 || c.height <= 0 || c.width > 8192 || c.height > 8192) {
      return std::nullopt;
    }
    if (j.contains("audio") && j["audio"].is_object()) {
      const auto& a = j["audio"];
      c.has_audio = true;
      c.audio_rate = a.value("rate", 0);
      c.audio_channels = a.value("channels", 0);
      c.audio_samples = a.value("samples", 0);
    }
    return c;
  } catch (...) {
    return std::nullopt;
  }
}

std::string make_control(std::string_view type) {
  nlohmann::json j;
  j["t"] = std::string(type);
  return j.dump();
}

}  // namespace phonecam
