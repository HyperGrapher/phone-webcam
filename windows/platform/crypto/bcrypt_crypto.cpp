// SPDX-License-Identifier: MIT
#include "bcrypt_crypto.h"

#include <windows.h>
#include <bcrypt.h>

#include <array>
#include <cstring>
#include <mutex>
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
    for (auto& c : cache_) {
      if (c.handle) BCryptDestroyKey(c.handle);
    }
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
    // The key schedule is built once per session key, not once per packet.
    std::lock_guard<std::mutex> lock(mu_);
    BCRYPT_KEY_HANDLE hkey = key_handle(key);
    if (!hkey) return false;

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
    return ok(s);
  }

  struct CachedKey {
    std::array<std::uint8_t, kAesKeySize> key{};
    BCRYPT_KEY_HANDLE handle = nullptr;
  };

  BCRYPT_KEY_HANDLE key_handle(ByteSpan key) const {
    for (const auto& c : cache_) {
      if (c.handle && std::memcmp(c.key.data(), key.data(), kAesKeySize) == 0) return c.handle;
    }
    CachedKey& slot = cache_[next_];
    next_ = (next_ + 1) % cache_.size();
    if (slot.handle) BCryptDestroyKey(slot.handle);
    slot.handle = nullptr;
    if (!ok(BCryptGenerateSymmetricKey(aes_alg_, &slot.handle, nullptr, 0, const_cast<PUCHAR>(key.data()),
                                       static_cast<ULONG>(key.size()), 0))) {
      return nullptr;
    }
    std::memcpy(slot.key.data(), key.data(), kAesKeySize);
    return slot.handle;
  }

  mutable std::mutex mu_;  // guards the cached keys and their use
  mutable std::array<CachedKey, 4> cache_;  // two directions, plus room across a reconnect
  mutable std::size_t next_ = 0;

  BCRYPT_ALG_HANDLE hmac_alg_ = nullptr;
  BCRYPT_ALG_HANDLE aes_alg_ = nullptr;
};

}  // namespace

std::unique_ptr<ICrypto> make_bcrypt_crypto() { return std::make_unique<BcryptCrypto>(); }

}  // namespace phonecam
