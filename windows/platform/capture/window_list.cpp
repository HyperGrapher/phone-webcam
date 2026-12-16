// SPDX-License-Identifier: MIT
#include "window_list.h"

#include <dwmapi.h>

namespace phonecam {
namespace {

struct Ctx {
  std::vector<WindowEntry>* out;
  std::size_t max;
};

BOOL CALLBACK Visit(HWND hwnd, LPARAM lp) {
  auto* c = reinterpret_cast<Ctx*>(lp);
  if (c->out->size() >= c->max) return FALSE;
  if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
  if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;  // dialogs and popups belong to another window
  const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
  if (ex & WS_EX_TOOLWINDOW) return TRUE;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == GetCurrentProcessId()) return TRUE;
  BOOL cloaked = FALSE;
  if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
  RECT r{};
  if (!GetWindowRect(hwnd, &r) || r.right - r.left < 64 || r.bottom - r.top < 64) return TRUE;

  wchar_t cls[64] = L"";
  GetClassNameW(hwnd, cls, 64);
  const std::wstring cn = cls;
  if (cn == L"Progman" || cn == L"WorkerW" || cn == L"Shell_TrayWnd" || cn == L"Windows.UI.Core.CoreWindow") return TRUE;

  wchar_t title[256] = L"";
  const int n = GetWindowTextW(hwnd, title, 256);
  if (n <= 0) return TRUE;
  c->out->push_back({hwnd, std::wstring(title, static_cast<std::size_t>(n))});
  return TRUE;
}

}  // namespace

std::vector<WindowEntry> list_capturable_windows(std::size_t max_entries) {
  std::vector<WindowEntry> out;
  Ctx c{&out, max_entries};
  EnumWindows(Visit, reinterpret_cast<LPARAM>(&c));
  return out;
}

}  // namespace phonecam
