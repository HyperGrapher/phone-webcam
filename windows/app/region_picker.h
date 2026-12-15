// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>

#include "phonecam/core/layout.h"

namespace phonecam {

/// Dims the whole desktop and lets the user drag a rectangle. Returns false if cancelled (Esc or right
/// click). `out` is in virtual-desktop pixels. Runs its own message loop; call from the UI thread.
bool pick_region(IRect* out);

}  // namespace phonecam
