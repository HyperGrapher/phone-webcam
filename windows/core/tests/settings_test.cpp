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
  const auto odd = settings_from_json(R"({"key_blob":"0102","last_port":99999,"pc_name":5,"phone_id":"xyz","audio_offset_ms":9999})");
  REQUIRE(odd.has_value());
  CHECK_FALSE(odd->paired());
  CHECK(odd->key_blob.empty());
  CHECK(odd->last_port == 47110);
  CHECK(odd->audio_offset_ms == 0);
  CHECK(odd->pc_name.empty());
  CHECK_FALSE(odd->phone_id.has_value());
}
