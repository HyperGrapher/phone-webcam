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
  j["mic_mode"] = s.mic_mode;
  j["phone_gain_pct"] = s.phone_gain_pct;
  j["pc_gain_pct"] = s.pc_gain_pct;
  j["mic_mute"] = s.mic_mute;
  j["loopback_id"] = s.loopback_id;
  j["loopback_name"] = s.loopback_name;
  j["source"] = s.source;
  j["source_monitor"] = s.source_monitor;
  j["source_region"] = {s.source_region.left, s.source_region.top, s.source_region.right, s.source_region.bottom};
  j["desktop_cursor"] = s.desktop_cursor;
  j["desktop_fill"] = s.desktop_fill;
  j["desktop_fps"] = s.desktop_fps;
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
    if (j.contains("mic_mode") && j["mic_mode"].is_string()) {
      const auto m = j["mic_mode"].get<std::string>();
      if (m == "phone" || m == "pc" || m == "both") s.mic_mode = m;
    }
    for (const char* key : {"phone_gain_pct", "pc_gain_pct"}) {
      if (j.contains(key) && j[key].is_number_integer()) {
        const auto g = j[key].get<long long>();
        if (g >= 0 && g <= 200) (std::string(key) == "phone_gain_pct" ? s.phone_gain_pct : s.pc_gain_pct) = static_cast<int>(g);
      }
    }
    if (j.contains("mic_mute") && j["mic_mute"].is_boolean()) s.mic_mute = j["mic_mute"].get<bool>();
    if (j.contains("loopback_id") && j["loopback_id"].is_string() && j["loopback_id"].get<std::string>().size() < 200) {
      s.loopback_id = j["loopback_id"].get<std::string>();
    }
    if (j.contains("loopback_name") && j["loopback_name"].is_string() && j["loopback_name"].get<std::string>().size() < 200) {
      s.loopback_name = j["loopback_name"].get<std::string>();
    }
    if (j.contains("audio_offset_ms") && j["audio_offset_ms"].is_number_integer()) {
      const auto o = j["audio_offset_ms"].get<long long>();
      if (o >= -200 && o <= 200) s.audio_offset_ms = static_cast<int>(o);
    }
    if (j.contains("source") && j["source"].is_string()) {
      const auto v = j["source"].get<std::string>();
      if (v == "phone" || v == "monitor" || v == "region") s.source = v;
    }
    if (j.contains("source_monitor") && j["source_monitor"].is_number_integer()) {
      const auto m = j["source_monitor"].get<long long>();
      if (m >= 0 && m < 64) s.source_monitor = static_cast<int>(m);
    }
    if (j.contains("source_region") && j["source_region"].is_array() && j["source_region"].size() == 4) {
      bool ok = true;
      int v[4] = {0, 0, 0, 0};
      for (int i = 0; i < 4; ++i) {
        const auto& e = j["source_region"][static_cast<std::size_t>(i)];
        if (!e.is_number_integer() || e.get<long long>() < 0 || e.get<long long>() > 100000) ok = false;
        else v[i] = static_cast<int>(e.get<long long>());
      }
      if (ok && v[2] > v[0] && v[3] > v[1]) s.source_region = {v[0], v[1], v[2], v[3]};
    }
    if (j.contains("desktop_cursor") && j["desktop_cursor"].is_boolean()) s.desktop_cursor = j["desktop_cursor"].get<bool>();
    if (j.contains("desktop_fill") && j["desktop_fill"].is_boolean()) s.desktop_fill = j["desktop_fill"].get<bool>();
    if (j.contains("desktop_fps") && j["desktop_fps"].is_number_integer()) {
      const auto f = j["desktop_fps"].get<long long>();
      if (f == 15 || f == 30) s.desktop_fps = static_cast<int>(f);
    }
    if (s.source == "region" && s.source_region.width() <= 0) s.source = "phone";  // a region needs its rectangle
    if (!s.pc_id) s.key_blob.clear();  // half a pairing is no pairing
    return s;
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace phonecam
