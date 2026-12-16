// SPDX-License-Identifier: MIT
#include "live_indicator.h"

#include <windows.h>

#include "../platform/common/capture_exclusion.h"

namespace phonecam {
namespace {

constexpr wchar_t kClass[] = L"PhoneCamLiveIndicator";
HWND g_hwnd = nullptr;
IRect g_area{};
bool g_unsupported = false;  // capture exclusion failed once: never flash the label again

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      RECT c;
      GetClientRect(hwnd, &c);
      HBRUSH red = CreateSolidBrush(RGB(214, 43, 43));
      FillRect(dc, &c, red);
      DeleteObject(red);
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, RGB(255, 255, 255));
      HFONT font = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
      HGDIOBJ old = SelectObject(dc, font);
      DrawTextW(dc, L"●  DESKTOP LIVE", -1, &c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, old);
      DeleteObject(font);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_NCHITTEST:
      return HTTRANSPARENT;
    case WM_ERASEBKGND:
      return 1;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

bool show_live_indicator(const IRect& area) {
  if (g_unsupported) return false;
  // Called every poll while live: only touch the window when the target area really changed, so it never
  // flickers (it used to be destroyed and recreated each time).
  if (g_hwnd) {
    if (area == g_area) return true;
    g_area = area;
    SetWindowPos(g_hwnd, HWND_TOPMOST, area.left + (area.width() - 190) / 2, area.top + 6, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    return true;
  }
  g_area = area;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);

  const int w = 190, h = 30;
  const int x = area.left + (area.width() - w) / 2;
  const int y = area.top + 6;
  g_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, kClass,
                           L"PhoneCam desktop live", WS_POPUP, x, y, w, h, nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return false;
  SetLayeredWindowAttributes(g_hwnd, 0, 235, LWA_ALPHA);
  if (!exclude_from_capture(g_hwnd)) {  // it would end up in the picture: do not show it
    DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    g_unsupported = true;
    return false;
  }
  HRGN round = CreateRoundRectRgn(0, 0, w + 1, h + 1, 16, 16);
  SetWindowRgn(g_hwnd, round, TRUE);
  ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
  return true;
}

void hide_live_indicator() {
  if (g_hwnd) {
    DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    g_area = IRect{};
  }
}

}  // namespace phonecam
