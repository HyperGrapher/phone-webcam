#include <doctest/doctest.h>

#include "phonecam/core/crypto.h"
#include "test_util.h"

using namespace phonecam;
using testutil::unhex;

TEST_CASE("HMAC-SHA256 vectors") {
  const auto vectors = testutil::load("primitives.json");  // must outlive the loop over its member
  for (const auto& v : vectors["hmac_sha256"]) {
    auto mac = testutil::crypto().hmac_sha256(unhex(v["key"]), unhex(v["data"]));
    CHECK(Bytes(mac.begin(), mac.end()) == unhex(v["mac"]));
  }
}

TEST_CASE("HMAC with empty key and empty data does not crash") {
  auto a = testutil::crypto().hmac_sha256({}, {});
  auto b = testutil::crypto().hmac_sha256(Bytes(32, 0), {});
  CHECK(a == b);  // HMAC pads short keys with zeros
}

TEST_CASE("HKDF-SHA256 vectors (RFC 5869 and project)") {
  const auto vectors = testutil::load("primitives.json");  // must outlive the loop over its member
  for (const auto& v : vectors["hkdf_sha256"]) {
    auto okm = hkdf_sha256(testutil::crypto(), unhex(v["ikm"]), unhex(v["salt"]), unhex(v["info"]),
                           v["length"]);
    CHECK(okm == unhex(v["okm"]));
  }
  CHECK(hkdf_sha256(testutil::crypto(), Bytes(4), {}, {}, 255 * 32 + 1).empty());
}

TEST_CASE("AES-256-GCM vectors") {
  const auto vectors = testutil::load("primitives.json");  // must outlive the loop over its member
  for (const auto& v : vectors["aes_256_gcm"]) {
    Bytes key = unhex(v["key"]), nonce = unhex(v["nonce"]), aad = unhex(v["aad"]);
    Bytes pt = unhex(v["plaintext"]), ct = unhex(v["ciphertext"]), tag = unhex(v["tag"]);

    Bytes out_ct(pt.size());
    Bytes out_tag(16);
    REQUIRE(testutil::crypto().aes256gcm_seal(key, nonce, aad, pt, out_ct.data(), out_tag.data()));
    CHECK(out_ct == ct);
    CHECK(out_tag == tag);

    Bytes out_pt(ct.size());
    CHECK(testutil::crypto().aes256gcm_open(key, nonce, aad, ct, tag, out_pt.data()));
    CHECK(out_pt == pt);

    Bytes bad_tag = tag;
    bad_tag[0] ^= 1;
    CHECK_FALSE(testutil::crypto().aes256gcm_open(key, nonce, aad, ct, bad_tag, out_pt.data()));
    Bytes bad_aad = aad;
    bad_aad.push_back(0);
    CHECK_FALSE(testutil::crypto().aes256gcm_open(key, nonce, bad_aad, ct, tag, out_pt.data()));
  }
}

TEST_CASE("constant_time_equal") {
  Bytes a{1, 2, 3}, b{1, 2, 3}, c{1, 2, 4}, d{1, 2};
  CHECK(constant_time_equal(a, b));
  CHECK_FALSE(constant_time_equal(a, c));
  CHECK_FALSE(constant_time_equal(a, d));
  CHECK(constant_time_equal({}, {}));
}
