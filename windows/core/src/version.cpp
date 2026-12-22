// SPDX-License-Identifier: MIT
#include "phonecam/core/version.h"

namespace phonecam {

#ifndef PHONECAM_VERSION
#define PHONECAM_VERSION "0.0-local"
#endif

std::string_view app_version() noexcept { return PHONECAM_VERSION; }

}  // namespace phonecam
