// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

#include "phonecam/core/layout.h"

namespace phonecam {

struct MonitorInfo {
  int adapter = 0;       // DXGI adapter index; the app captures from adapter 0 (see DesktopCapture)
  int output = 0;        // output index on that adapter
  std::wstring device;   // for example \\.\DISPLAY2
  IRect rect;            // virtual-desktop pixels
  bool primary = false;
};

/// All attached monitors in a stable order: adapter 0 first, then the others.
std::vector<MonitorInfo> list_monitors();

}  // namespace phonecam
