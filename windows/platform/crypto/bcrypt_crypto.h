// SPDX-License-Identifier: MIT
#pragma once
#include <memory>

#include "phonecam/core/crypto.h"

namespace phonecam {

/// ICrypto backed by Windows CNG (BCrypt). Thread-safe; algorithm handles are
/// opened once and shared.
std::unique_ptr<ICrypto> make_bcrypt_crypto();

}  // namespace phonecam
