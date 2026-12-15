// SPDX-License-Identifier: MIT
// PhoneCam.exe: M0 skeleton. A single-instance tray icon with a Quit item.
#include <windows.h>
#include <shellapi.h>

#include <cwchar>

#include "phonecam/core/version.h"

namespace {

constexpr UINT kTrayMsg = WM_APP + 1;
constexpr UINT kCmdQuit = 1001;
constexpr wchar_t kClass[] = L"PhoneCamTrayWindow";
constexpr wchar_t kMutex[] = L"Local\\PhoneCam.SingleInstance";

NOTIFYICONDATAW g_nid{};

void AddTrayIcon(HWND hwnd) {
  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = hwnd;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  g_nid.uCallbackMessage = kTrayMsg;
  g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  wcscpy_s(g_nid.szTip, L"PhoneCam");
  Shell_NotifyIconW(NIM_ADD, &g_nid);
}

void ShowMenu(HWND hwnd) {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"PhoneCam (no source yet)");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kCmdQuit, L"Quit");
  POINT pt;
  GetCursorPos(&pt);
  SetForegroundWindow(hwnd);  // required so the menu closes on outside click
  TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
  DestroyMenu(menu);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE:
      AddTrayIcon(hwnd);
      return 0;
    case kTrayMsg:
      if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) ShowMenu(hwnd);
      return 0;
    case WM_COMMAND:
      if (LOWORD(wp) == kCmdQuit) DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutex);
  if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

  WNDCLASSW wc{};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);
  // Message-only window: receives tray and (later) hotkey messages.
  HWND hwnd = CreateWindowExW(0, kClass, L"PhoneCam", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst,
                              nullptr);
  if (!hwnd) return 1;

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CloseHandle(mutex);
  return static_cast<int>(msg.wParam);
}
