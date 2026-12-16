// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>

namespace phonecam {

/// Hides a window of ours from screen capture (Desktop Duplication, Windows.Graphics.Capture, other
/// recorders) so the camera never films the preview, the pair window or the "live" indicator.
/// Needs Windows 10 version 2004; returns false on older systems (the window then stays visible).
inline bool exclude_from_capture(HWND hwnd) {
  constexpr DWORD kExcludeFromCapture = 0x00000011;  // WDA_EXCLUDEFROMCAPTURE
  return hwnd && SetWindowDisplayAffinity(hwnd, kExcludeFromCapture) != 0;
}

}  // namespace phonecam
