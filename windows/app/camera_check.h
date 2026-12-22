// SPDX-License-Identifier: MIT
#pragma once
// The tray's view of the installed camera: a registry check for the menu, and "Check camera...",
// which runs PhoneCamCheck.exe (next to PhoneCam.exe) and shows what it prints.
#include <windows.h>

namespace phonecam {

/// The filter is registered, its DLL exists and the camera is in the video input list.
bool camera_installed();

/// Runs the check in the background and shows the result in a message box. One at a time.
void run_camera_check();

}  // namespace phonecam
