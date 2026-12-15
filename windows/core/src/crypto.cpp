// SPDX-License-Identifier: MIT
#include "phonecam/core/crypto.h"

namespace phonecam {

bool constant_time_equal(ByteSpan a, ByteSpan b) noexcept {
  if (a.size() != b.size()) return false;
  std::uint8_t diff = 0;
  for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<std::uint8_t>(a[i] ^ b[i]);
  return diff == 0;
}

Mac hmac_sha256_parts(const ICrypto& c, ByteSpan key, std::initializer_list<ByteSpan> parts) {
  Bytes joined;
  for (ByteSpan p : parts) joined.insert(joined.end(), p.begin(), p.end());
  return c.hmac_sha256(key, joined);
}

Bytes hkdf_sha256(const ICrypto& c, ByteSpan ikm, ByteSpan salt, ByteSpan info,
                  std::size_t length) {
  if (length > 255 * kMacSize) return {};
  const Mac zero_salt{};  // RFC 5869: empty salt means HashLen zero bytes
  const ByteSpan salt_used = salt.empty() ? ByteSpan(zero_salt) : salt;
  const Mac prk = c.hmac_sha256(salt_used, ikm);

  Bytes okm;
  okm.reserve(length + kMacSize);
  Mac t{};
  std::size_t t_len = 0;
  for (std::uint8_t counter = 1; okm.size() < length; ++counter) {
    const std::uint8_t ctr[1] = {counter};
    t = hmac_sha256_parts(c, prk, {ByteSpan(t.data(), t_len), info, ByteSpan(ctr, 1)});
    t_len = kMacSize;
    okm.insert(okm.end(), t.begin(), t.end());
  }
  okm.resize(length);
  return okm;
}

}  // namespace phonecam
