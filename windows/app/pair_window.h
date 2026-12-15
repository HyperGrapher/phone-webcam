// SPDX-License-Identifier: MIT
#pragma once
// The "Pair phone" window: a QR code and a live status line. UI thread only.
#include <windows.h>

#include <functional>
#include <string>

namespace phonecam {

/// Returns the line shown under the QR code. Called about twice a second.
using PairStatusFn = std::function<std::wstring()>;

/// Shows (or replaces the contents of) the pair window with a QR code for `uri`.
void show_pair_window(HWND owner, const std::string& uri, PairStatusFn status);
void close_pair_window();

}  // namespace phonecam
