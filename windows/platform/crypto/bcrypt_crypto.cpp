// SPDX-License-Identifier: MIT
#include "bcrypt_crypto.h"

#include <windows.h>
#include <bcrypt.h>

#include <cstring>
#include <stdexcept>

namespace phonecam {
namespace {

bool ok(NTSTATUS s) { return s >= 0; }

class BcryptCrypto final : public ICrypto {
 public:
  BcryptCrypto() {
    if (!ok(BCryptOpenAlgorithmProvider(&hmac_alg_, BCRYPT_SHA256_ALGORITHM, nullptr,
                                        BCRYPT_ALG_HANDLE_HMAC_FLAG)))
      throw std::runtime_error("BCrypt: HMAC-SHA256 unavailable");
    if (!ok(BCryptOpenAlgorithmProvider(&aes_alg_, BCRYPT_AES_ALGORITHM, nullptr, 0)))
      throw std::runtime_error("BCrypt: AES unavailable");
    if (!ok(BCryptSetProperty(aes_alg_, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              sizeof(BCRYPT_CHAIN_MODE_GCM), 0)))
      throw std::runtime_error("BCrypt: GCM unavailable");
  }
  ~BcryptCrypto() override {
    if (hmac_alg_) BCryptCloseAlgorithmProvider(hmac_alg_, 0);
    if (aes_alg_) BCryptCloseAlgorithmProvider(aes_alg_, 0);
  }

  Mac hmac_sha256(ByteSpan key, ByteSpan data) const override {
    Mac out{};
    // BCryptHash is the one-shot form (Windows 10+). A null secret with length 0 is allowed.
    NTSTATUS s = BCryptHash(hmac_alg_, const_cast<PUCHAR>(key.data()),
                            static_cast<ULONG>(key.size()), const_cast<PUCHAR>(data.data()),
                            static_cast<ULONG>(data.size()), out.data(),
                            static_cast<ULONG>(out.size()));
    if (!ok(s)) throw std::runtime_error("BCryptHash failed");
    return out;
  }

  bool aes256gcm_seal(ByteSpan key, ByteSpan nonce, ByteSpan aad, ByteSpan pt, std::uint8_t* ct,
                      std::uint8_t* tag) const override {
    return run(key, nonce, aad, pt, ct, tag, /*encrypt=*/true);
  }

  bool aes256gcm_open(ByteSpan key, ByteSpan nonce, ByteSpan aad, ByteSpan ct, ByteSpan tag,
                      std::uint8_t* pt) const override {
    if (tag.size() != kGcmTagSize) return false;
    std::uint8_t tag_copy[kGcmTagSize];
    std::memcpy(tag_copy, tag.data(), kGcmTagSize);
    return run(key, nonce, aad, ct, pt, tag_copy, /*encrypt=*/false);
  }

 private:
  bool run(ByteSpan key, ByteSpan nonce, ByteSpan aad, ByteSpan in, std::uint8_t* out,
           std::uint8_t* tag, bool encrypt) const {
    if (key.size() != kAesKeySize || nonce.size() != kGcmNonceSize) return false;
    BCRYPT_KEY_HANDLE hkey = nullptr;
    if (!ok(BCryptGenerateSymmetricKey(aes_alg_, &hkey, nullptr, 0, const_cast<PUCHAR>(key.data()),
                                       static_cast<ULONG>(key.size()), 0)))
      return false;

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = const_cast<PUCHAR>(nonce.data());
    info.cbNonce = static_cast<ULONG>(nonce.size());
    info.pbAuthData = aad.empty() ? nullptr : const_cast<PUCHAR>(aad.data());
    info.cbAuthData = static_cast<ULONG>(aad.size());
    info.pbTag = tag;
    info.cbTag = kGcmTagSize;

    // CNG rejects null buffers even for zero length; use a dummy byte for empty input.
    std::uint8_t dummy = 0;
    PUCHAR in_p = in.empty() ? &dummy : const_cast<PUCHAR>(in.data());
    PUCHAR out_p = in.empty() ? &dummy : out;
    ULONG done = 0;
    NTSTATUS s = encrypt ? BCryptEncrypt(hkey, in_p, static_cast<ULONG>(in.size()), &info, nullptr,
                                         0, out_p, static_cast<ULONG>(in.size()), &done, 0)
                         : BCryptDecrypt(hkey, in_p, static_cast<ULONG>(in.size()), &info, nullptr,
                                         0, out_p, static_cast<ULONG>(in.size()), &done, 0);
    BCryptDestroyKey(hkey);
    return ok(s);
  }

  BCRYPT_ALG_HANDLE hmac_alg_ = nullptr;
  BCRYPT_ALG_HANDLE aes_alg_ = nullptr;
};

}  // namespace

std::unique_ptr<ICrypto> make_bcrypt_crypto() { return std::make_unique<BcryptCrypto>(); }

}  // namespace phonecam
