// SPDX-License-Identifier: MIT
// PhoneCam.exe: a single-instance tray app. Pairs with the phone (QR code), finds it on the Wi-Fi
// automatically, and feeds its picture to the PhoneCam virtual camera.
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cwchar>
#include <memory>
#include <string>

#include "../platform/audio/audio_devices.h"
#include "pair_window.h"
#include "phone_session.h"
#include "phonecam/core/version.h"
#include "resource.h"
#include "settings_store.h"

namespace {

using phonecam::LinkConfig;
using phonecam::LinkConnected;
using phonecam::LinkProblem;
using phonecam::LinkSnapshot;
using phonecam::LinkState;

constexpr UINT kTrayMsg = WM_APP + 1;
constexpr UINT kMsgConnected = WM_APP + 2;  // lParam: LinkConnected* (heap, freed by the handler)
constexpr UINT kCmdQuit = 1001;
constexpr UINT kCmdPreview = 1002;
constexpr UINT kCmdPair = 1004;
constexpr UINT kCmdForget = 1005;
constexpr UINT kCmdManual = 1006;
constexpr UINT kCmdAuto = 1007;
constexpr UINT kCmdMicSetup = 1008;
constexpr UINT kCmdSyncLater = 1009;
constexpr UINT kCmdSyncEarlier = 1010;
constexpr UINT kCmdSyncReset = 1011;
constexpr UINT_PTR kTipTimer = 1;
constexpr wchar_t kClass[] = L"PhoneCamTrayWindow";
constexpr wchar_t kMutex[] = L"Local\\PhoneCam.SingleInstance";

NOTIFYICONDATAW g_nid{};
HWND g_hwnd = nullptr;
phonecam::PhoneSession g_session;
phonecam::SessionOptions g_options;
phonecam::SettingsStore g_store;
phonecam::Settings g_settings;  // UI thread only
bool g_manual = false;          // connected by typed address instead of automatic search

std::string Narrow(const std::wstring& w) {
  std::string s;
  for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
  return s;
}

std::wstring Widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

// Starts (or restarts) the session with the stored pairing. The preview window stays hidden unless asked.
bool StartSession(const std::string& manual_host, bool show_preview) {
  const auto key = phonecam::pair_key_of(g_settings);
  if (!key || !g_settings.pc_id) return false;
  g_session.stop();
  LinkConfig cfg;
  cfg.key = *key;
  cfg.pc_id = *g_settings.pc_id;
  cfg.phone_id = g_settings.phone_id;
  cfg.manual_host = manual_host;
  cfg.last_host = g_settings.last_host;
  cfg.port = g_settings.last_port;
  g_manual = !manual_host.empty();
  phonecam::SessionOptions opt = g_options;
  opt.show_preview = show_preview;
  HWND notify = g_hwnd;
  g_session.start(cfg, [notify](const LinkConnected& c) {
    PostMessageW(notify, kMsgConnected, 0, reinterpret_cast<LPARAM>(new LinkConnected(c)));
  }, opt);
  return true;
}

std::wstring StatusLine() {
  if (!g_settings.paired()) return L"Not paired";
  if (!g_session.running()) return L"Paired, not running";
  const LinkSnapshot s = g_session.status();
  const std::wstring phone = g_settings.phone_name.empty() ? L"phone" : Widen(g_settings.phone_name);
  switch (s.state) {
    case LinkState::Connected: return L"Connected to " + phone;
    case LinkState::Connecting: return L"Connecting to " + phone + L"...";
    case LinkState::Searching: break;
  }
  switch (s.problem) {
    case LinkProblem::WrongKey: return L"Phone has a different key: pair again";
    case LinkProblem::PhoneRefused: return L"Phone refused this PC: pair again";
    case LinkProblem::OtherPhone: return L"Another phone answered: pair again to switch phones";
    default: break;
  }
  return L"Searching for " + phone + L"...";
}

std::wstring PairStatusLine() {
  if (!g_session.running()) return L"Starting...";
  const LinkSnapshot s = g_session.status();
  if (s.state == LinkState::Connected) {
    const std::wstring phone = g_settings.phone_name.empty() ? L"The phone" : Widen(g_settings.phone_name);
    return phone + L" is paired and connected. You can close this window.";
  }
  return L"Waiting for the phone to scan the code and start streaming...";
}

void SavePairingEvent(const LinkConnected& c) {
  g_settings.last_host = c.host;
  g_settings.last_port = c.port;
  if (!g_settings.phone_id) g_settings.phone_id = c.phone_id;
  if (!c.phone_name.empty()) g_settings.phone_name = c.phone_name;
  g_store.save(g_settings);
}

void DoPair(HWND owner) {
  const auto info = phonecam::create_pairing(g_settings);
  if (!info) {
    MessageBoxW(owner, L"Could not create a pairing key. Windows refused to protect it for your account.", L"PhoneCam", MB_ICONERROR);
    return;
  }
  g_store.save(g_settings);
  StartSession({}, false);
  phonecam::show_pair_window(owner, phonecam::make_pairing_uri(*info), PairStatusLine);
}

void DoForget(HWND owner) {
  if (MessageBoxW(owner, L"Forget the paired phone? You will need to scan a new QR code.", L"PhoneCam",
                  MB_YESNO | MB_ICONQUESTION) != IDYES) {
    return;
  }
  g_session.stop();
  phonecam::close_pair_window();
  phonecam::clear_pairing(g_settings);
  g_store.save(g_settings);
}

INT_PTR CALLBACK ConnectProc(HWND dlg, UINT msg, WPARAM wp, LPARAM) {
  switch (msg) {
    case WM_INITDIALOG:
      SetDlgItemTextW(dlg, IDC_IP, Widen(g_settings.last_host).c_str());
      return TRUE;
    case WM_COMMAND:
      if (LOWORD(wp) == IDOK) {
        wchar_t buf[128];
        GetDlgItemTextW(dlg, IDC_IP, buf, 128);
        std::wstring host = buf;
        while (!host.empty() && host.back() == L' ') host.pop_back();
        while (!host.empty() && host.front() == L' ') host.erase(host.begin());
        if (host.empty()) return TRUE;
        StartSession(Narrow(host), true);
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

void AskManual(HWND owner) {
  if (!g_settings.paired()) {
    MessageBoxW(owner, L"Pair a phone first (Pair phone...). The connection is always encrypted and needs the pairing.", L"PhoneCam", MB_ICONINFORMATION);
    return;
  }
  DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CONNECT), owner, ConnectProc, 0);
}

std::wstring MicLine(phonecam::MicSetup state) {
  switch (state) {
    case phonecam::MicSetup::Ready: return L"Microphone: PhoneMic Output is ready";
    case phonecam::MicSetup::NeedsRename: return L"Microphone: rename the VB-CABLE recording device";
    case phonecam::MicSetup::CableMissing: break;
  }
  return L"Microphone: VB-CABLE is not installed";
}

// Walks the user through VB-CABLE: install it, then rename its recording device to "PhoneMic Output".
void MicGuide(HWND owner) {
  const auto info = phonecam::check_mic_setup();
  switch (info.result.state) {
    case phonecam::MicSetup::Ready:
      MessageBoxW(owner,
                  L"The microphone is ready.\n\nIn Zoom, Meet, Discord and other apps choose the microphone "
                  L"\"PhoneMic Output\". The phone's voice plays into it while the phone is connected.",
                  L"PhoneCam microphone", MB_ICONINFORMATION);
      return;
    case phonecam::MicSetup::NeedsRename:
      if (MessageBoxW(owner,
                      L"VB-CABLE is installed. One step is left: give its microphone the name PhoneMic Output.\n\n"
                      L"1. Click Yes. The Windows sound settings open on the Recording tab.\n"
                      L"2. Right-click \"CABLE Output\" and choose Properties.\n"
                      L"3. In the name box at the top type:  PhoneMic Output  and click OK.\n"
                      L"4. Choose \"PhoneMic Output\" as the microphone in your apps.\n\n"
                      L"Open the sound settings now?",
                      L"PhoneCam microphone", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        ShellExecuteW(owner, L"open", L"control.exe", L"mmsys.cpl,,1", nullptr, SW_SHOWNORMAL);
      }
      return;
    case phonecam::MicSetup::CableMissing:
      if (MessageBoxW(owner,
                      L"PhoneCam sends the phone's voice into a free virtual audio cable called VB-CABLE, "
                      L"made by VB-Audio. It is not installed.\n\n"
                      L"1. Click Yes to open the download page and download the VB-CABLE pack.\n"
                      L"2. Unzip it, right-click VBCABLE_Setup_x64.exe and choose Run as administrator, "
                      L"then Install Driver.\n"
                      L"3. Restart Windows, then open this guide again from the tray menu.\n\n"
                      L"Open the download page now?",
                      L"PhoneCam microphone", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        ShellExecuteW(owner, L"open", L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL);
      }
      return;
  }
}

void ChangeSync(int delta_ms, bool reset) {
  int v = reset ? 0 : g_settings.audio_offset_ms + delta_ms;
  if (v < -200) v = -200;
  if (v > 200) v = 200;
  g_settings.audio_offset_ms = v;
  g_options.audio_offset_ms = v;
  g_session.set_audio_offset(v);
  g_store.save(g_settings);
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

void UpdateTip() {
  const std::wstring tip = L"PhoneCam: " + StatusLine();
  if (tip == g_nid.szTip) return;
  wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);
  g_nid.uFlags = NIF_TIP;
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void ShowMenu(HWND hwnd) {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, StatusLine().c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kCmdPair, g_settings.paired() ? L"Pair a new phone..." : L"Pair phone...");
  if (g_settings.paired()) AppendMenuW(menu, MF_STRING, kCmdForget, L"Forget pairing");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  {
    const auto mic = phonecam::check_mic_setup();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, MicLine(mic.result.state).c_str());
    AppendMenuW(menu, MF_STRING, kCmdMicSetup,
                mic.result.state == phonecam::MicSetup::Ready ? L"Microphone help..." : L"Set up microphone...");
    HMENU sync = CreatePopupMenu();
    AppendMenuW(sync, MF_STRING, kCmdSyncLater, L"Sound later (+10 ms)");
    AppendMenuW(sync, MF_STRING, kCmdSyncEarlier, L"Sound earlier (-10 ms)");
    AppendMenuW(sync, MF_STRING, kCmdSyncReset, L"Reset to automatic");
    const std::wstring label = L"Lip sync correction: " + std::to_wstring(g_settings.audio_offset_ms) + L" ms";
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sync), label.c_str());  // freed with the menu
  }
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  if (g_session.running()) AppendMenuW(menu, MF_STRING, kCmdPreview, L"Show phone preview");
  AppendMenuW(menu, MF_STRING, kCmdManual, L"Connect by IP address...");
  if (g_manual) AppendMenuW(menu, MF_STRING, kCmdAuto, L"Search for the phone automatically");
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
      g_hwnd = hwnd;
      AddTrayIcon(hwnd);
      SetTimer(hwnd, kTipTimer, 2000, nullptr);
      return 0;
    case WM_TIMER:
      if (wp == kTipTimer) UpdateTip();
      return 0;
    case kTrayMsg:
      if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) ShowMenu(hwnd);
      if (LOWORD(lp) == WM_LBUTTONDBLCLK && !g_settings.paired()) DoPair(hwnd);
      return 0;
    case kMsgConnected: {
      std::unique_ptr<LinkConnected> c(reinterpret_cast<LinkConnected*>(lp));
      SavePairingEvent(*c);
      return 0;
    }
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case kCmdQuit: DestroyWindow(hwnd); break;
        case kCmdPair: DoPair(hwnd); break;
        case kCmdForget: DoForget(hwnd); break;
        case kCmdPreview: g_session.show_preview(); break;
        case kCmdManual: AskManual(hwnd); break;
        case kCmdAuto: StartSession({}, false); break;
        case kCmdMicSetup: MicGuide(hwnd); break;
        case kCmdSyncLater: ChangeSync(10, false); break;
        case kCmdSyncEarlier: ChangeSync(-10, false); break;
        case kCmdSyncReset: ChangeSync(0, true); break;
      }
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd, kTipTimer);
      phonecam::close_pair_window();
      g_session.stop();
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

  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // audio endpoint queries on the UI thread
  g_settings = g_store.load();
  g_options.audio_offset_ms = g_settings.audio_offset_ms;

  WNDCLASSW wc{};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);
  // Message-only window: receives tray and (later) hotkey messages.
  HWND hwnd = CreateWindowExW(0, kClass, L"PhoneCam", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
  if (!hwnd) return 1;

  // Developer shortcuts: --out 1920x1080 sets the camera size, --phone IP connects to that address
  // (still encrypted: the PC must be paired).
  std::string manual;
  int argc = 0;
  if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i + 1 < argc; ++i) {
      if (std::wstring(argv[i]) == L"--out") {  // multiples of 4
        int w = 0, h = 0;
        if (swscanf_s(argv[i + 1], L"%dx%d", &w, &h) == 2 && w >= 160 && h >= 120 && w <= 4096 &&
            h <= 4096 && w % 4 == 0 && h % 4 == 0) {
          g_options.out_width = w;
          g_options.out_height = h;
        }
      }
      if (std::wstring(argv[i]) == L"--phone") manual = Narrow(argv[i + 1]);
    }
    LocalFree(argv);
  }

  // Paired already: start looking for the phone right away, so the camera works after a reboot with
  // nothing to click. The preview window stays hidden until asked for.
  if (g_settings.paired()) StartSession(manual, !manual.empty());

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CloseHandle(mutex);
  CoUninitialize();
  return static_cast<int>(msg.wParam);
}
