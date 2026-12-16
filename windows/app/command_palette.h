// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace phonecam {

struct PaletteCommand {
  std::wstring label;           // what the user sees and types to search
  std::function<void()> run;
};

/// Shows the command menu in the middle of the screen the mouse is on. Up/Down and Enter pick, typing
/// filters, 1-9 picks a visible row, Esc or clicking elsewhere closes it. The chosen command is not run
/// inside the palette: `run_message` is posted to `owner` with lParam = new std::function<void()>*, which
/// the owner must run and delete. Returns at once (non-modal). The window is hidden from screen capture.
void show_command_palette(HWND owner, UINT run_message, std::vector<PaletteCommand> commands);
bool command_palette_open();
void close_command_palette();

}  // namespace phonecam
