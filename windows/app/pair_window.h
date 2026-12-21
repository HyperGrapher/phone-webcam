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
/// on_closed runs when the window is closed, by the user or by close_pair_window().
void show_pair_window(HWND owner, const std::string& uri, PairStatusFn status, std::function<void()> on_closed);
void close_pair_window();

}  // namespace phonecam
