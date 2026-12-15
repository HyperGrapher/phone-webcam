// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace phonecam {

struct WindowEntry {
  HWND hwnd = nullptr;
  std::wstring title;
};

/// Visible top-level windows worth offering as a camera source, front to back. Skips this process's own
/// windows, tool windows, cloaked (other virtual desktop) and minimised windows, and the shell.
std::vector<WindowEntry> list_capturable_windows(std::size_t max_entries = 24);

}  // namespace phonecam
