// SPDX-License-Identifier: MIT
#include "region_picker.h"

#include <algorithm>
#include <string>

#include "../platform/common/capture_exclusion.h"
#include "dpi.h"

namespace phonecam {
namespace {

constexpr wchar_t kClass[] = L"PhoneCamRegionPicker";

struct State {
  POINT origin{};       // virtual-desktop position of the window's top-left
  bool dragging = false;
  bool done = false;
  bool ok = false;
  POINT a{}, b{};       // drag corners, client coordinates
} g;

RECT current_rect() {
  return {(std::min)(g.a.x, g.b.x), (std::min)(g.a.y, g.b.y), (std::max)(g.a.x, g.b.x), (std::max)(g.a.y, g.b.y)};
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_LBUTTONDOWN:
      g.dragging = true;
      g.a = g.b = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      SetCapture(hwnd);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_MOUSEMOVE:
      if (g.dragging) {
        g.b = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    case WM_LBUTTONUP:
      if (g.dragging) {
        g.dragging = false;
        ReleaseCapture();
        g.b = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        g.ok = true;
        g.done = true;
      }
      return 0;
    case WM_RBUTTONDOWN:
      g.done = true;
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) g.done = true;
      return 0;
    case WM_SETCURSOR:
      SetCursor(LoadCursorW(nullptr, IDC_CROSS));
      return TRUE;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC screen = BeginPaint(hwnd, &ps);
      RECT c;
      GetClientRect(hwnd, &c);
      // Draw off screen: the window spans every monitor and repaints on each mouse move.
      HDC dc = CreateCompatibleDC(screen);
      HBITMAP buffer = CreateCompatibleBitmap(screen, c.right, c.bottom);
      HGDIOBJ old_buffer = SelectObject(dc, buffer);
      HBRUSH dark = CreateSolidBrush(RGB(10, 12, 14));
      FillRect(dc, &c, dark);
      DeleteObject(dark);
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, RGB(232, 234, 237));
      // The window spans every monitor: size the text for the one under the mouse.
      POINT mp;
      GetCursorPos(&mp);
      HMONITOR mon = MonitorFromPoint(mp, MONITOR_DEFAULTTOPRIMARY);
      const UINT dpi = monitor_dpi(mon);
      HFONT font = ui_font(22, FW_SEMIBOLD, dpi);
      HGDIOBJ old = SelectObject(dc, font);
      // The hint sits on the monitor under the mouse, not at the far corner of a multi-monitor desktop.
      MONITORINFO mi{};
      mi.cbSize = sizeof(mi);
      GetMonitorInfoW(mon, &mi);
      RECT hint{mi.rcMonitor.left - g.origin.x, mi.rcMonitor.top - g.origin.y + scaled(40, dpi), mi.rcMonitor.right - g.origin.x,
                mi.rcMonitor.top - g.origin.y + scaled(90, dpi)};
      DrawTextW(dc, L"Drag to choose the area for the camera. Esc or right-click cancels.", -1, &hint, DT_CENTER | DT_SINGLELINE);
      if (g.dragging || g.ok) {
        const RECT r = current_rect();
        HBRUSH inside = CreateSolidBrush(RGB(120, 124, 130));
        FillRect(dc, &r, inside);
        DeleteObject(inside);
        HBRUSH red = CreateSolidBrush(RGB(231, 76, 60));
        FrameRect(dc, &r, red);
        RECT r2{r.left - 1, r.top - 1, r.right + 1, r.bottom + 1};
        FrameRect(dc, &r2, red);
        DeleteObject(red);
        const std::wstring label = std::to_wstring(r.right - r.left) + L" x " + std::to_wstring(r.bottom - r.top);
        RECT lr{r.left, (std::max)(0L, r.top - scaled(30, dpi)), r.left + scaled(200, dpi), r.top};
        DrawTextW(dc, label.c_str(), -1, &lr, DT_LEFT | DT_SINGLELINE | DT_BOTTOM);
      }
      SelectObject(dc, old);
      DeleteObject(font);
      BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
      SelectObject(dc, old_buffer);
      DeleteObject(buffer);
      DeleteDC(dc);
      EndPaint(hwnd, &ps);
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

bool pick_region(IRect* out) {
  static bool active = false;
  if (active) return false;  // one picker at a time (the menu and hotkeys still work while it is open)
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);

  const int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
  const int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
  g = State{};
  g.origin = {x, y};
  HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW, kClass, L"PhoneCam region", WS_POPUP, x, y, w, h,
                              nullptr, nullptr, inst, nullptr);
  if (!hwnd) return false;
  active = true;
  SetLayeredWindowAttributes(hwnd, 0, 150, LWA_ALPHA);
  exclude_from_capture(hwnd);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  SetFocus(hwnd);

  MSG msg{};
  while (!g.done) {
    const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
    if (got <= 0) {
      if (got == 0) PostQuitMessage(static_cast<int>(msg.wParam));  // the app is quitting: pass it on
      break;
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  DestroyWindow(hwnd);
  active = false;
  if (!g.ok) return false;
  const RECT r = current_rect();
  *out = {r.left + g.origin.x, r.top + g.origin.y, r.right + g.origin.x, r.bottom + g.origin.y};
  return true;
}

}  // namespace phonecam
