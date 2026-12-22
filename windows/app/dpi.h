// SPDX-License-Identifier: MIT
#pragma once
// The app is per-monitor DPI aware, so every size it draws is scaled by hand: sizes in the code are
// those at 100 % (96 DPI).
#include <windows.h>

#include <shellscalingapi.h>

namespace phonecam {

inline int scaled(int value, UINT dpi) { return MulDiv(value, static_cast<int>(dpi), 96); }

inline UINT monitor_dpi(HMONITOR monitor) {
  UINT x = 96, y = 96;
  return SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) ? x : 96;
}

/// Segoe UI, `px` pixels high at 100 %. The caller deletes it.
inline HFONT ui_font(int px, int weight, UINT dpi) {
  return CreateFontW(-scaled(px, dpi), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

}  // namespace phonecam
