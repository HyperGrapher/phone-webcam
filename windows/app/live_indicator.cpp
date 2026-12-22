// SPDX-License-Identifier: MIT
#include "live_indicator.h"

#include <windows.h>

#include "../platform/common/capture_exclusion.h"
#include "dpi.h"

namespace phonecam {
namespace {

constexpr wchar_t kClass[] = L"PhoneCamLiveIndicator";
HWND g_hwnd = nullptr;
IRect g_area{};
bool g_unsupported = false;  // capture exclusion failed once: never flash the label again
UINT g_dpi = 96;             // of the monitor the label is on

UINT area_dpi(const IRect& area) {
  const RECT r{area.left, area.top, area.right, area.bottom};
  return monitor_dpi(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST));
}

/// Puts the label at the top centre of `area`, sized for that monitor.
void place(const IRect& area) {
  g_dpi = area_dpi(area);
  const int w = scaled(190, g_dpi), h = scaled(30, g_dpi), round = scaled(16, g_dpi);
  SetWindowPos(g_hwnd, HWND_TOPMOST, area.left + (area.width() - w) / 2, area.top + scaled(6, g_dpi), w, h, SWP_NOACTIVATE);
  SetWindowRgn(g_hwnd, CreateRoundRectRgn(0, 0, w + 1, h + 1, round, round), TRUE);
  InvalidateRect(g_hwnd, nullptr, TRUE);
}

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
      HFONT font = ui_font(15, FW_SEMIBOLD, g_dpi);
      HGDIOBJ old = SelectObject(dc, font);
      DrawTextW(dc, L"●  DESKTOP LIVE", -1, &c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, old);
      DeleteObject(font);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_DPICHANGED:  // the scale of its monitor changed (or it moved to another one)
      if (g_hwnd && area_dpi(g_area) != g_dpi) place(g_area);
      return 0;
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
    if (area == g_area && area_dpi(area) == g_dpi) return true;
    g_area = area;
    place(area);
    return true;
  }
  g_area = area;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);

  g_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, kClass,
                           L"PhoneCam desktop live", WS_POPUP, area.left, area.top, 1, 1, nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return false;
  SetLayeredWindowAttributes(g_hwnd, 0, 235, LWA_ALPHA);
  if (!exclude_from_capture(g_hwnd)) {  // it would end up in the picture: do not show it
    DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    g_unsupported = true;
    return false;
  }
  place(area);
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
