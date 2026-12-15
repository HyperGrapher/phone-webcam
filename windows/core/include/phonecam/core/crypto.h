// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstddef>
#include <initializer_list>

#include "phonecam/core/bytes.h"

namespace phonecam {

inline constexpr std::size_t kMacSize = 32;
inline constexpr std::size_t kAesKeySize = 32;
inline constexpr std::size_t kGcmNonceSize = 12;
inline constexpr std::size_t kGcmTagSize = 16;

using Mac = std::array<std::uint8_t, kMacSize>;

/// Primitive crypto the core needs. Implemented with BCrypt on Windows
/// (windows/platform/crypto) and OpenSSL for tests on Linux. Everything above
/// (HKDF, handshake, framing) is portable code in this library.
class ICrypto {
 public:
  virtual ~ICrypto() = default;

  virtual Mac hmac_sha256(ByteSpan key, ByteSpan data) const = 0;

  /// ct_out has plaintext.size() bytes (may alias nothing); tag_out has 16 bytes.
  virtual bool aes256gcm_seal(ByteSpan key, ByteSpan nonce12, ByteSpan aad, ByteSpan plaintext,
                              std::uint8_t* ct_out, std::uint8_t* tag_out) const = 0;

  /// Returns false when the tag does not verify. pt_out has ciphertext.size() bytes.
  virtual bool aes256gcm_open(ByteSpan key, ByteSpan nonce12, ByteSpan aad, ByteSpan ciphertext,
                              ByteSpan tag16, std::uint8_t* pt_out) const = 0;
};

/// Compares without early exit. Different lengths compare unequal.
bool constant_time_equal(ByteSpan a, ByteSpan b) noexcept;

/// HMAC over the concatenation of the parts.
Mac hmac_sha256_parts(const ICrypto& c, ByteSpan key, std::initializer_list<ByteSpan> parts);

/// RFC 5869 HKDF-SHA256. length must be <= 255 * 32; otherwise returns empty.
Bytes hkdf_sha256(const ICrypto& c, ByteSpan ikm, ByteSpan salt, ByteSpan info, std::size_t length);

}  // namespace phonecam
