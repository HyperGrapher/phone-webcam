// SPDX-License-Identifier: MIT
#pragma once
// What the PC remembers (settings.json). The pairing key is stored only as an opaque blob that the
// platform layer has protected with DPAPI; the core never sees it in clear text on disk.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "phonecam/core/bytes.h"
#include "phonecam/core/handshake.h"

namespace phonecam {

struct Settings {
  std::optional<Id> pc_id;
  Bytes key_blob;  // DPAPI-protected pair key; empty = not paired
  std::string pc_name;
  std::optional<Id> phone_id;  // learned from the first successful handshake
  std::string phone_name;
  std::string last_host;  // last address the phone answered on
  std::uint16_t last_port = 47110;
  int audio_offset_ms = 0;  // lip-sync correction, -200..200; positive delays the sound

  bool paired() const { return pc_id.has_value() && !key_blob.empty(); }
};

std::string settings_to_json(const Settings& s);
/// Tolerant: unknown keys are ignored, bad or missing fields keep their defaults. nullopt only for
/// text that is not a JSON object.
std::optional<Settings> settings_from_json(std::string_view text);

}  // namespace phonecam
