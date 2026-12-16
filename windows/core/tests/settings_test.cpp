// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include "phonecam/core/settings.h"

using namespace phonecam;

TEST_CASE("settings round trip") {
  Settings s;
  Id id{};
  for (std::size_t i = 0; i < id.size(); ++i) id[i] = static_cast<std::uint8_t>(i + 1);
  s.pc_id = id;
  s.key_blob = {1, 2, 3, 250};
  s.pc_name = "Büro-PC \"1\"";
  id[0] = 99;
  s.phone_id = id;
  s.phone_name = "Galaxy S7 edge";
  s.last_host = "192.168.1.50";
  s.last_port = 47112;
  s.audio_offset_ms = -30;
  s.mic_mode = "both";
  s.phone_gain_pct = 80;
  s.pc_gain_pct = 150;
  s.mic_mute = true;
  s.loopback_id = "{0.0.0.00000000}.{abc}";
  s.loopback_name = "Speakers";
  s.source = "region";
  s.source_monitor = 1;
  s.source_region = {100, 50, 740, 530};
  s.desktop_cursor = false;
  s.desktop_fill = true;
  s.desktop_fps = 15;

  const auto back = settings_from_json(settings_to_json(s));
  REQUIRE(back.has_value());
  CHECK(back->pc_id == s.pc_id);
  CHECK(back->key_blob == s.key_blob);
  CHECK(back->pc_name == s.pc_name);
  CHECK(back->phone_id == s.phone_id);
  CHECK(back->phone_name == s.phone_name);
  CHECK(back->last_host == s.last_host);
  CHECK(back->last_port == 47112);
  CHECK(back->audio_offset_ms == -30);
  CHECK(back->mic_mode == "both");
  CHECK(back->phone_gain_pct == 80);
  CHECK(back->pc_gain_pct == 150);
  CHECK(back->mic_mute);
  CHECK(back->loopback_id == s.loopback_id);
  CHECK(back->loopback_name == "Speakers");
  CHECK(back->source == "region");
  CHECK(back->source_monitor == 1);
  CHECK(back->source_region == IRect{100, 50, 740, 530});
  CHECK_FALSE(back->desktop_cursor);
  CHECK(back->desktop_fill);
  CHECK(back->desktop_fps == 15);
  CHECK(back->paired());
}

TEST_CASE("settings are tolerant of damage") {
  CHECK_FALSE(settings_from_json("not json").has_value());
  CHECK_FALSE(settings_from_json("[1,2]").has_value());
  const auto empty = settings_from_json("{}");
  REQUIRE(empty.has_value());
  CHECK_FALSE(empty->paired());
  CHECK(empty->last_port == 47110);

  // A key with no PC id, a bad port and wrong types never produce a half pairing.
  const auto odd = settings_from_json(R"({"key_blob":"0102","last_port":99999,"pc_name":5,"phone_id":"xyz","audio_offset_ms":9999,"source":"window","desktop_fps":24,"mic_mode":"x","phone_gain_pct":500,"pc_gain_pct":-3,"mic_mute":"yes"})");
  REQUIRE(odd.has_value());
  CHECK_FALSE(odd->paired());
  CHECK(odd->key_blob.empty());
  CHECK(odd->last_port == 47110);
  CHECK(odd->audio_offset_ms == 0);
  CHECK(odd->mic_mode == "phone");
  CHECK(odd->phone_gain_pct == 100);
  CHECK(odd->pc_gain_pct == 100);
  CHECK_FALSE(odd->mic_mute);
  CHECK(odd->source == "phone");
  CHECK(odd->desktop_fps == 30);
  const auto bad_region = settings_from_json(R"({"source":"region"})");
  REQUIRE(bad_region.has_value());
  CHECK(bad_region->source == "phone");
  CHECK(odd->pc_name.empty());
  CHECK_FALSE(odd->phone_id.has_value());
}
