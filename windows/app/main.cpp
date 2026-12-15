// SPDX-License-Identifier: MIT
// PhoneCam.exe: a single-instance tray icon. M3 adds the debug phone preview window.
#include <windows.h>
#include <shellapi.h>

#include <cwchar>
#include <string>

#include "phonecam/core/version.h"
#include "preview_session.h"
#include "resource.h"

namespace {

constexpr UINT kTrayMsg = WM_APP + 1;
constexpr UINT kCmdQuit = 1001;
constexpr UINT kCmdPreview = 1002;
constexpr unsigned short kPhonePort = 47110;
constexpr wchar_t kClass[] = L"PhoneCamTrayWindow";
constexpr wchar_t kMutex[] = L"Local\\PhoneCam.SingleInstance";

NOTIFYICONDATAW g_nid{};
phonecam::PreviewSession g_preview;

std::wstring LoadLastHost() {
  wchar_t buf[128] = L"";
  DWORD size = sizeof(buf);
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\PhoneCam", L"DebugHost", RRF_RT_REG_SZ, nullptr, buf,
               &size);
  return buf;
}

void SaveLastHost(const std::wstring& host) {
  RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\PhoneCam", L"DebugHost", REG_SZ, host.c_str(),
                  static_cast<DWORD>((host.size() + 1) * sizeof(wchar_t)));
}

std::string Narrow(const std::wstring& w) {
  std::string s;
  for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
  return s;
}

INT_PTR CALLBACK ConnectProc(HWND dlg, UINT msg, WPARAM wp, LPARAM) {
  switch (msg) {
    case WM_INITDIALOG:
      SetDlgItemTextW(dlg, IDC_IP, LoadLastHost().c_str());
      return TRUE;
    case WM_COMMAND:
      if (LOWORD(wp) == IDOK) {
        wchar_t buf[128];
        GetDlgItemTextW(dlg, IDC_IP, buf, 128);
        std::wstring host = buf;
        while (!host.empty() && host.back() == L' ') host.pop_back();
        while (!host.empty() && host.front() == L' ') host.erase(host.begin());
        if (host.empty()) return TRUE;
        SaveLastHost(host);
        g_preview.start(Narrow(host), kPhonePort);
        EndDialog(dlg, IDOK);
        return TRUE;
      }
      if (LOWORD(wp) == IDCANCEL) {
        EndDialog(dlg, IDCANCEL);
        return TRUE;
      }
      break;
  }
  return FALSE;
}

void AskAndConnect(HWND owner) {
  if (g_preview.running()) {
    g_preview.start("", 0);  // already running: just bring the window forward
    return;
  }
  DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CONNECT), owner, ConnectProc, 0);
}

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
  AppendMenuW(menu, MF_STRING, kCmdPreview, L"Debug: show phone preview...");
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
      if (LOWORD(wp) == kCmdPreview) AskAndConnect(hwnd);
      return 0;
    case WM_DESTROY:
      g_preview.stop();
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

  // Developer shortcut: PhoneCam.exe --phone 192.168.1.20 opens the preview straight away.
  int argc = 0;
  if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i + 1 < argc; ++i) {
      if (std::wstring(argv[i]) == L"--phone") g_preview.start(Narrow(argv[i + 1]), kPhonePort);
    }
    LocalFree(argv);
  }

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CloseHandle(mutex);
  return static_cast<int>(msg.wParam);
}
