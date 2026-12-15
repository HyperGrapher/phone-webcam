// SPDX-License-Identifier: MIT
#include "secure_store.h"

#include <windows.h>

#include <bcrypt.h>
#include <wincrypt.h>

namespace phonecam {

std::optional<Bytes> dpapi_protect(ByteSpan plain) {
  DATA_BLOB in{static_cast<DWORD>(plain.size()), const_cast<BYTE*>(plain.data())};
  DATA_BLOB out{};
  if (!CryptProtectData(&in, L"PhoneCam pairing key", nullptr, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &out)) {
    return std::nullopt;
  }
  Bytes b(out.pbData, out.pbData + out.cbData);
  LocalFree(out.pbData);
  return b;
}

std::optional<Bytes> dpapi_unprotect(ByteSpan blob) {
  DATA_BLOB in{static_cast<DWORD>(blob.size()), const_cast<BYTE*>(blob.data())};
  DATA_BLOB out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
    return std::nullopt;
  }
  Bytes b(out.pbData, out.pbData + out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return b;
}

bool random_bytes(std::uint8_t* out, std::size_t n) {
  return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

}  // namespace phonecam
