// Test-only crypto backend (Linux/macOS). Production code uses BCrypt on Windows.
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include "test_util.h"

namespace {

class OpenSslCrypto final : public phonecam::ICrypto {
 public:
  phonecam::Mac hmac_sha256(phonecam::ByteSpan key, phonecam::ByteSpan data) const override {
    phonecam::Mac out{};
    unsigned int len = 0;
    static const std::uint8_t empty = 0;
    HMAC(EVP_sha256(), key.empty() ? &empty : key.data(), static_cast<int>(key.size()),
         data.empty() ? &empty : data.data(), data.size(), out.data(), &len);
    return out;
  }

  bool aes256gcm_seal(phonecam::ByteSpan key, phonecam::ByteSpan nonce, phonecam::ByteSpan aad,
                      phonecam::ByteSpan pt, std::uint8_t* ct, std::uint8_t* tag) const override {
    EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
    int n = 0;
    bool ok = EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
              EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
              EVP_EncryptInit_ex(c, nullptr, nullptr, key.data(), nonce.data()) == 1;
    if (ok && !aad.empty()) ok = EVP_EncryptUpdate(c, nullptr, &n, aad.data(), (int)aad.size()) == 1;
    if (ok && !pt.empty()) ok = EVP_EncryptUpdate(c, ct, &n, pt.data(), (int)pt.size()) == 1;
    if (ok) ok = EVP_EncryptFinal_ex(c, ct + pt.size(), &n) == 1;
    if (ok) ok = EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    EVP_CIPHER_CTX_free(c);
    return ok;
  }

  bool aes256gcm_open(phonecam::ByteSpan key, phonecam::ByteSpan nonce, phonecam::ByteSpan aad,
                      phonecam::ByteSpan ct, phonecam::ByteSpan tag,
                      std::uint8_t* pt) const override {
    EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
    int n = 0;
    std::uint8_t tag_copy[16];
    std::copy(tag.begin(), tag.end(), tag_copy);
    bool ok = EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
              EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
              EVP_DecryptInit_ex(c, nullptr, nullptr, key.data(), nonce.data()) == 1;
    if (ok && !aad.empty()) ok = EVP_DecryptUpdate(c, nullptr, &n, aad.data(), (int)aad.size()) == 1;
    if (ok && !ct.empty()) ok = EVP_DecryptUpdate(c, pt, &n, ct.data(), (int)ct.size()) == 1;
    if (ok) ok = EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, tag_copy) == 1;
    if (ok) ok = EVP_DecryptFinal_ex(c, pt + ct.size(), &n) == 1;
    EVP_CIPHER_CTX_free(c);
    return ok;
  }
};

}  // namespace

const phonecam::ICrypto& testutil::crypto() {
  static OpenSslCrypto c;
  return c;
}
