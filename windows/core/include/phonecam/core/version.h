// SPDX-License-Identifier: MIT
#pragma once
#include <string_view>

namespace phonecam {

/// Wire protocol version spoken by this build (see protocol/spec.md).
inline constexpr unsigned kProtocolVersion = 1;

/// Human readable application version.
std::string_view app_version() noexcept;

}  // namespace phonecam
