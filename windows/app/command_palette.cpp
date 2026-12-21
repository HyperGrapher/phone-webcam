// SPDX-License-Identifier: MIT
#include "command_palette.h"

#include <algorithm>

#include "../platform/common/capture_exclusion.h"
#include "dpi.h"
#include "phonecam/core/command_filter.h"

namespace phonecam {
namespace {

constexpr wchar_t kClass[] = L"PhoneCamCommandPalette";
constexpr int kWidth = 620, kRowH = 36, kHeader = 58, kMaxRows = 12, kPad = 10;

struct State {
  HWND hwnd = nullptr, owner = nullptr;
  UINT run_message = 0;
  std::vector<PaletteCommand> commands;
  std::vector<int> shown;  // indices into commands
  std::wstring query;
  int sel = 0, top = 0;
  HFONT font = nullptr, small_font = nullptr;
  UINT dpi = 96;
} g;

int S(int v) { return scaled(v, g.dpi); }

void CreateFonts() {
  if (g.font) DeleteObject(g.font);
  if (g.small_font) DeleteObject(g.small_font);
  g.font = ui_font(19, FW_NORMAL, g.dpi);
  g.small_font = ui_font(14, FW_NORMAL, g.dpi);
}

std::string Narrow(const std::wstring& w) {
  std::string s;
  for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '\x01');  // non-ASCII never matches a query
  return s;
}

void Refilter() {
  std::vector<std::string> labels;
  for (const auto& c : g.commands) labels.push_back(Narrow(c.label));
  g.shown = filter_commands(Narrow(g.query), labels);
  g.sel = 0;
  g.top = 0;
}

int VisibleRows() { return (std::min)(kMaxRows, (std::max)(1, static_cast<int>(g.shown.size()))); }

void Resize() {
  POINT pt;
  GetCursorPos(&pt);
  const HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
  if (const UINT dpi = monitor_dpi(monitor); dpi != g.dpi || !g.font) {
    g.dpi = dpi;
    CreateFonts();
  }
  const int w = S(kWidth), h = S(kHeader + VisibleRows() * kRowH + kPad), round_by = S(14);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  GetMonitorInfoW(monitor, &mi);
  const int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
  const int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
  SetWindowPos(g.hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
  HRGN round = CreateRoundRectRgn(0, 0, w + 1, h + 1, round_by, round_by);
  SetWindowRgn(g.hwnd, round, TRUE);
}

void Choose(int row) {
  if (row < 0 || row >= static_cast<int>(g.shown.size())) return;
  auto* fn = new std::function<void()>(g.commands[static_cast<std::size_t>(g.shown[static_cast<std::size_t>(row)])].run);
  HWND owner = g.owner;
  const UINT msg = g.run_message;
  close_command_palette();
  if (!PostMessageW(owner, msg, 0, reinterpret_cast<LPARAM>(fn))) delete fn;
}

void Move(int d) {
  const int n = static_cast<int>(g.shown.size());
  if (n == 0) return;
  g.sel = (g.sel + d + n) % n;
  if (g.sel < g.top) g.top = g.sel;
  if (g.sel >= g.top + kMaxRows) g.top = g.sel - kMaxRows + 1;
  InvalidateRect(g.hwnd, nullptr, FALSE);
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE) close_command_palette();
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) close_command_palette();
      else if (wp == VK_DOWN) Move(1);
      else if (wp == VK_UP) Move(-1);
      else if (wp == VK_RETURN) Choose(g.sel);
      return 0;
    case WM_CHAR:
      if (wp == 8) {  // backspace
        if (!g.query.empty()) {
          g.query.pop_back();
          Refilter();
          Resize();
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (wp >= L'1' && wp <= L'9' && g.query.empty()) {
        Choose(g.top + static_cast<int>(wp - L'1'));
      } else if (wp >= 32 && wp != 127) {
        g.query.push_back(static_cast<wchar_t>(wp));
        Refilter();
        Resize();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    case WM_MOUSEWHEEL:
      Move(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1);
      return 0;
    case WM_DPICHANGED:
      g.dpi = HIWORD(wp);
      CreateFonts();
      Resize();  // centred on its monitor again, so the suggested rectangle is not used
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_MOUSEMOVE: {
      const int row = (static_cast<short>(HIWORD(lp)) - S(kHeader)) / S(kRowH);
      if (static_cast<short>(HIWORD(lp)) >= S(kHeader) && row >= 0 && row < VisibleRows() && g.top + row != g.sel &&
          g.top + row < static_cast<int>(g.shown.size())) {
        g.sel = g.top + row;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }
    case WM_LBUTTONDOWN: {
      const int y = static_cast<short>(HIWORD(lp));
      if (y >= S(kHeader)) Choose(g.top + (y - S(kHeader)) / S(kRowH));
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC wdc = BeginPaint(hwnd, &ps);
      RECT c;
      GetClientRect(hwnd, &c);
      // Draw into a memory bitmap first, so the list never flickers while typing.
      HDC dc = CreateCompatibleDC(wdc);
      HBITMAP bmp = CreateCompatibleBitmap(wdc, c.right, c.bottom);
      HGDIOBJ oldbmp = SelectObject(dc, bmp);
      HBRUSH bg = CreateSolidBrush(RGB(24, 27, 33));
      FillRect(dc, &c, bg);
      DeleteObject(bg);
      SetBkMode(dc, TRANSPARENT);
      HGDIOBJ oldfont = SelectObject(dc, g.font);
      // Search line
      RECT q{S(kPad + 8), S(12), c.right - S(kPad + 8), S(kHeader - 8)};
      SetTextColor(dc, g.query.empty() ? RGB(130, 138, 150) : RGB(240, 242, 245));
      const std::wstring qtext = g.query.empty() ? L"Type to search commands..." : g.query;
      DrawTextW(dc, qtext.c_str(), -1, &q, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      HPEN line = CreatePen(PS_SOLID, 1, RGB(52, 57, 66));
      HGDIOBJ oldpen = SelectObject(dc, line);
      MoveToEx(dc, 0, S(kHeader - 2), nullptr);
      LineTo(dc, c.right, S(kHeader - 2));
      SelectObject(dc, oldpen);
      DeleteObject(line);
      if (g.shown.empty()) {
        RECT r{S(kPad + 8), S(kHeader), c.right, S(kHeader + kRowH)};
        SetTextColor(dc, RGB(130, 138, 150));
        DrawTextW(dc, L"No matching command", -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      }
      for (int i = 0; i < VisibleRows() && g.top + i < static_cast<int>(g.shown.size()); ++i) {
        const int idx = g.top + i;
        RECT row{S(kPad), S(kHeader) + i * S(kRowH), c.right - S(kPad), S(kHeader) + (i + 1) * S(kRowH)};
        if (idx == g.sel) {
          HBRUSH hl = CreateSolidBrush(RGB(44, 78, 130));
          HGDIOBJ ob = SelectObject(dc, hl);
          HPEN none = static_cast<HPEN>(GetStockObject(NULL_PEN));
          HGDIOBJ op = SelectObject(dc, none);
          RoundRect(dc, row.left, row.top + S(2), row.right, row.bottom - S(2), S(8), S(8));
          SelectObject(dc, op);
          SelectObject(dc, ob);
          DeleteObject(hl);
        }
        RECT num{row.left + S(10), row.top, row.left + S(34), row.bottom};
        if (g.query.empty() && i < 9) {
          SelectObject(dc, g.small_font);
          SetTextColor(dc, RGB(130, 138, 150));
          const std::wstring n = std::to_wstring(i + 1);
          DrawTextW(dc, n.c_str(), -1, &num, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
          SelectObject(dc, g.font);
        }
        RECT label{row.left + S(38), row.top, row.right - S(8), row.bottom};
        SetTextColor(dc, RGB(232, 234, 237));
        DrawTextW(dc, g.commands[static_cast<std::size_t>(g.shown[static_cast<std::size_t>(idx)])].label.c_str(), -1, &label,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      }
      SelectObject(dc, oldfont);
      BitBlt(wdc, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
      SelectObject(dc, oldbmp);
      DeleteObject(bmp);
      DeleteDC(dc);
      EndPaint(hwnd, &ps);
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

bool command_palette_open() { return g.hwnd != nullptr; }

void close_command_palette() {
  if (!g.hwnd) return;
  HWND h = g.hwnd;
  g.hwnd = nullptr;  // before DestroyWindow, so WM_ACTIVATE/WM_DESTROY cannot re-enter
  DestroyWindow(h);
  if (g.font) DeleteObject(g.font);
  if (g.small_font) DeleteObject(g.small_font);
  g.font = g.small_font = nullptr;
  g.commands.clear();
  g.shown.clear();
}

void show_command_palette(HWND owner, UINT run_message, std::vector<PaletteCommand> commands) {
  if (g.hwnd) {  // pressing the hotkey again closes it
    close_command_palette();
    return;
  }
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassW(&wc);

  g = State{};
  g.owner = owner;
  g.run_message = run_message;
  g.commands = std::move(commands);
  Refilter();
  g.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"PhoneCam commands", WS_POPUP, 0, 0, kWidth, 200,
                           nullptr, nullptr, inst, nullptr);
  if (!g.hwnd) return;
  exclude_from_capture(g.hwnd);
  Resize();
  ShowWindow(g.hwnd, SW_SHOW);
  // The hotkey press lets us take the foreground; without it we still show, and close on the first click away.
  SetForegroundWindow(g.hwnd);
  SetFocus(g.hwnd);
}

}  // namespace phonecam
