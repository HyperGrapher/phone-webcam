// SPDX-License-Identifier: MIT
#include "phonecam/core/settings.h"

#include <nlohmann/json.hpp>

#include "phonecam/core/pairing.h"

namespace phonecam {
namespace {
std::optional<Id> id_from(const nlohmann::json& j, const char* key) {
  if (!j.contains(key) || !j[key].is_string()) return std::nullopt;
  const auto b = from_hex(j[key].get<std::string>());
  if (!b || b->size() != kIdSize) return std::nullopt;
  Id id;
  std::copy(b->begin(), b->end(), id.begin());
  return id;
}
}  // namespace

std::string settings_to_json(const Settings& s) {
  nlohmann::json j;
  j["version"] = 1;
  if (s.pc_id) j["pc_id"] = to_hex(*s.pc_id);
  if (!s.key_blob.empty()) j["key_blob"] = to_hex(s.key_blob);
  j["pc_name"] = s.pc_name;
  if (s.phone_id) j["phone_id"] = to_hex(*s.phone_id);
  j["phone_name"] = s.phone_name;
  j["last_host"] = s.last_host;
  j["last_port"] = s.last_port;
  j["audio_offset_ms"] = s.audio_offset_ms;
  return j.dump(2);
}

std::optional<Settings> settings_from_json(std::string_view text) {
  try {
    const auto j = nlohmann::json::parse(text.begin(), text.end());
    if (!j.is_object()) return std::nullopt;
    Settings s;
    s.pc_id = id_from(j, "pc_id");
    if (j.contains("key_blob") && j["key_blob"].is_string()) {
      if (auto b = from_hex(j["key_blob"].get<std::string>())) s.key_blob = *b;
    }
    if (j.contains("pc_name") && j["pc_name"].is_string()) s.pc_name = j["pc_name"].get<std::string>();
    s.phone_id = id_from(j, "phone_id");
    if (j.contains("phone_name") && j["phone_name"].is_string()) s.phone_name = j["phone_name"].get<std::string>();
    if (j.contains("last_host") && j["last_host"].is_string()) s.last_host = j["last_host"].get<std::string>();
    if (j.contains("last_port") && j["last_port"].is_number_integer()) {
      const auto p = j["last_port"].get<long long>();
      if (p > 0 && p < 65536) s.last_port = static_cast<std::uint16_t>(p);
    }
    if (j.contains("audio_offset_ms") && j["audio_offset_ms"].is_number_integer()) {
      const auto o = j["audio_offset_ms"].get<long long>();
      if (o >= -200 && o <= 200) s.audio_offset_ms = static_cast<int>(o);
    }
    if (!s.pc_id) s.key_blob.clear();  // half a pairing is no pairing
    return s;
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace phonecam
