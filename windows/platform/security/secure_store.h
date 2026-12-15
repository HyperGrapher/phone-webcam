// SPDX-License-Identifier: MIT
#pragma once
// Windows-only helpers for secrets: DPAPI (bound to the Windows user) and the system RNG.
#include <optional>

#include "phonecam/core/bytes.h"

namespace phonecam {

/// Encrypts with the current user's DPAPI key. nullopt on failure.
std::optional<Bytes> dpapi_protect(ByteSpan plain);
std::optional<Bytes> dpapi_unprotect(ByteSpan blob);

/// Cryptographically secure random bytes (BCryptGenRandom). Returns false on failure.
bool random_bytes(std::uint8_t* out, std::size_t n);

}  // namespace phonecam
