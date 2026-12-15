// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include "phonecam/core/pairing.h"
#include "test_util.h"

using namespace phonecam;

namespace {
Id id_from_hex(const std::string& s) { return testutil::unhex_array<16>(s); }
}  // namespace

TEST_CASE("pairing URIs from the shared vectors round trip") {
  const auto v = testutil::load("pairing.json");
  const Id pc = id_from_hex(v["pc_id"]);
  const PairKey key = testutil::unhex_array<32>(v["key"]);
  for (const auto& c : v["uris"]) {
    PairingInfo info;
    info.pc_id = pc;
    info.key = key;
    info.pc_name = c["name"].get<std::string>();
    for (const auto& ip : c["ips"]) info.ips.push_back(ip.get<std::string>());
    CHECK(make_pairing_uri(info) == c["uri"].get<std::string>());

    const auto parsed = parse_pairing_uri(c["uri"].get<std::string>());
    REQUIRE(parsed.has_value());
    CHECK(parsed->pc_id == pc);
    CHECK(parsed->key == key);
    CHECK(parsed->pc_name == info.pc_name);
    CHECK(parsed->ips == info.ips);
  }
}

TEST_CASE("bad pairing URIs are rejected") {
  const auto v = testutil::load("pairing.json");
  for (const auto& bad : v["bad_uris"]) CHECK_FALSE(parse_pairing_uri(bad.get<std::string>()).has_value());
  CHECK_FALSE(parse_pairing_uri("phonecam://pair?v=1&pc=%%%&k=%%%").has_value());
  CHECK_FALSE(parse_pairing_uri("phonecam://pair?v=1&pc=AAAA&k=AAAA&n=%E9").has_value());  // invalid UTF-8
  CHECK_FALSE(parse_pairing_uri("phonecam://pair?v=1&pc=AAAA&k=AAAA&n=%4").has_value());   // truncated escape
}

TEST_CASE("discovery packets match the vectors") {
  const auto v = testutil::load("pairing.json");
  const auto& d = v["discovery"];
  const Id pc = id_from_hex(v["pc_id"]);
  CHECK(make_discovery_query(pc) == testutil::unhex(d["query"]));

  const auto reply = testutil::unhex(d["reply"]);
  const auto parsed = parse_discovery_reply(reply);
  REQUIRE(parsed.has_value());
  CHECK(parsed->phone_id == id_from_hex(d["phone_id"]));
  CHECK(parsed->port == d["phone_port"].get<int>());
  CHECK(parsed->name == d["phone_name"].get<std::string>());

  for (const auto& bad : d["bad_replies"]) CHECK_FALSE(parse_discovery_reply(testutil::unhex(bad)).has_value());
}

TEST_CASE("base64url, percent and hex encoders") {
  for (std::size_t n = 0; n < 40; ++n) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(i * 37 + n);
    CHECK(base64url_decode(base64url_encode(b)) == b);
    CHECK(from_hex(to_hex(b)) == b);
  }
  CHECK_FALSE(base64url_decode("A").has_value());
  CHECK_FALSE(base64url_decode("AB+/").has_value());
  CHECK_FALSE(base64url_decode("AB=").has_value());
  CHECK_FALSE(base64url_decode("AB").has_value());  // non-zero padding bits: not canonical
  CHECK(base64url_decode("AA").has_value());
  CHECK(percent_encode("a b/é") == "a%20b%2F%C3%A9");
  CHECK(percent_decode("a%20b%2F%C3%A9") == std::string("a b/é"));
  CHECK_FALSE(from_hex("abc").has_value());
  CHECK_FALSE(from_hex("zz").has_value());
}
