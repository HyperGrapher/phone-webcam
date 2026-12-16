// SPDX-License-Identifier: MIT
#pragma once
#include "phonecam/core/layout.h"

namespace phonecam {

/// Shows a red "DESKTOP LIVE" label at the top centre of `area` (virtual-desktop pixels). The label is
/// hidden from screen capture, so the camera does not film it; if Windows cannot do that (older than
/// Windows 10 2004) nothing is shown on screen and false is returned (the tray icon still turns red).
bool show_live_indicator(const IRect& area);
void hide_live_indicator();

}  // namespace phonecam
