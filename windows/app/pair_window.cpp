// SPDX-License-Identifier: MIT
#include "pair_window.h"

#include "dpi.h"

#include "../platform/common/capture_exclusion.h"

#include <dwmapi.h>

#include <algorithm>
#include <vector>

#include "qrcodegen.hpp"

namespace phonecam {
namespace {

constexpr wchar_t kClass[] = L"PhoneCamPairWindow";
constexpr UINT_PTR kTimer = 1;

struct State {
  HWND hwnd = nullptr;
  std::vector<std::vector<bool>> modules;
  PairStatusFn status;
  std::function<void()> on_closed;
  std::wstring last_status;
} g;

void draw(HDC dc, const RECT& client, UINT dpi) {
  const auto s = [dpi](int v) { return scaled(v, dpi); };
  HBRUSH bg = CreateSolidBrush(RGB(0x15, 0x17, 0x1a));
  FillRect(dc, &client, bg);
  DeleteObject(bg);

  SetBkMode(dc, TRANSPARENT);
  HFONT title = ui_font(22, FW_SEMIBOLD, dpi);
  HFONT body = ui_font(15, FW_NORMAL, dpi);
  HGDIOBJ old = SelectObject(dc, title);
  SetTextColor(dc, RGB(0x7e, 0xe0, 0xa8));
  RECT r{s(20), s(14), client.right - s(20), s(48)};
  DrawTextW(dc, L"Pair your phone", -1, &r, DT_LEFT | DT_SINGLELINE);

  SelectObject(dc, body);
  SetTextColor(dc, RGB(0xe8, 0xea, 0xed));
  r = {s(20), s(54), client.right - s(20), s(110)};
  DrawTextW(dc, L"On the phone: open PhoneCam, tap Pair with PC, and scan this code. Then tap Start streaming. Both must be on the same Wi-Fi.", -1, &r, DT_LEFT | DT_WORDBREAK);

  // QR: white square with a quiet zone of 4 modules, as the QR standard asks.
  const int n = static_cast<int>(g.modules.size());
  const int quiet = 4;
  const int avail = (std::min)(static_cast<int>(client.right) - s(40), static_cast<int>(client.bottom) - s(230));
  const int cell = (std::max)(2, avail / (n + 2 * quiet));
  const int side = cell * (n + 2 * quiet);
  const int x0 = (client.right - side) / 2, y0 = s(118);
  RECT white{x0, y0, x0 + side, y0 + side};
  HBRUSH w = CreateSolidBrush(RGB(255, 255, 255));
  FillRect(dc, &white, w);
  DeleteObject(w);
  HBRUSH black = CreateSolidBrush(RGB(0, 0, 0));
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      if (!g.modules[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)]) continue;
      RECT m{x0 + (x + quiet) * cell, y0 + (y + quiet) * cell, x0 + (x + quiet + 1) * cell, y0 + (y + quiet + 1) * cell};
      FillRect(dc, &m, black);
    }
  }
  DeleteObject(black);

  SetTextColor(dc, RGB(0x9a, 0xa0, 0xa6));
  r = {s(20), y0 + side + s(14), client.right - s(20), client.bottom - s(10)};
  DrawTextW(dc, g.last_status.c_str(), -1, &r, DT_LEFT | DT_WORDBREAK);

  SelectObject(dc, old);
  DeleteObject(title);
  DeleteObject(body);
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_TIMER:
      if (wp == kTimer && g.status) {
        const std::wstring s = g.status();
        if (s != g.last_status) {
          g.last_status = s;
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      }
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      RECT c;
      GetClientRect(hwnd, &c);
      // Double buffer: no flicker when the status line changes.
      HDC mem = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, c.right, c.bottom);
      HGDIOBJ old = SelectObject(mem, bmp);
      draw(mem, c, GetDpiForWindow(hwnd));
      BitBlt(dc, 0, 0, c.right, c.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, old);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_DPICHANGED: {
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd, kTimer);
      g.hwnd = nullptr;
      g.status = nullptr;
      if (auto closed = std::move(g.on_closed)) {
        g.on_closed = nullptr;
        closed();
      }
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void show_pair_window(HWND owner, const std::string& uri, PairStatusFn status, std::function<void()> on_closed) {
  qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(uri.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
  g.modules.assign(static_cast<std::size_t>(qr.getSize()), std::vector<bool>(static_cast<std::size_t>(qr.getSize())));
  for (int y = 0; y < qr.getSize(); ++y)
    for (int x = 0; x < qr.getSize(); ++x) g.modules[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] = qr.getModule(x, y);
  g.status = std::move(status);
  g.on_closed = std::move(on_closed);
  g.last_status = g.status ? g.status() : L"";

  if (g.hwnd) {
    InvalidateRect(g.hwnd, nullptr, FALSE);
    ShowWindow(g.hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g.hwnd);
    return;
  }
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);
  g.hwnd = CreateWindowExW(0, kClass, L"PhoneCam - pair phone", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           CW_USEDEFAULT, CW_USEDEFAULT, 520, 720, owner, nullptr, inst, nullptr);
  if (!g.hwnd) return;
  // Now that the window has a monitor: scale it, but keep it inside that monitor's work area.
  const UINT dpi = GetDpiForWindow(g.hwnd);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);
  const int width = (std::min)(scaled(520, dpi), static_cast<int>(mi.rcWork.right - mi.rcWork.left));
  const int height = (std::min)(scaled(720, dpi), static_cast<int>(mi.rcWork.bottom - mi.rcWork.top));
  RECT at{};
  GetWindowRect(g.hwnd, &at);
  const int x = (std::max)(static_cast<int>(mi.rcWork.left), (std::min)(static_cast<int>(at.left), static_cast<int>(mi.rcWork.right) - width));
  const int y = (std::max)(static_cast<int>(mi.rcWork.top), (std::min)(static_cast<int>(at.top), static_cast<int>(mi.rcWork.bottom) - height));
  SetWindowPos(g.hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
  phonecam::exclude_from_capture(g.hwnd);  // the QR holds the pairing key: never film it
  BOOL dark = TRUE;
  if (FAILED(DwmSetWindowAttribute(g.hwnd, 20, &dark, sizeof(dark)))) DwmSetWindowAttribute(g.hwnd, 19, &dark, sizeof(dark));
  SetTimer(g.hwnd, kTimer, 500, nullptr);
  ShowWindow(g.hwnd, SW_SHOWNORMAL);
  SetForegroundWindow(g.hwnd);
}

void close_pair_window() {
  if (g.hwnd) DestroyWindow(g.hwnd);
}

}  // namespace phonecam
