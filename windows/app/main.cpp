// SPDX-License-Identifier: MIT
// PhoneCam.exe: a single-instance tray app. Pairs with the phone (QR code), finds it on the Wi-Fi
// automatically, and feeds its picture to the PhoneCam virtual camera.
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cwchar>
#include <functional>
#include <optional>
#include <vector>
#include <memory>
#include <string>

#include "../platform/audio/audio_devices.h"
#include "../platform/capture/monitors.h"
#include "../platform/capture/window_capture.h"
#include "../platform/capture/window_list.h"
#include "../platform/audio/wasapi_loopback.h"
#include "camera_check.h"
#include "command_palette.h"
#include "live_indicator.h"
#include "region_picker.h"
#include "source_spec.h"
#include "pair_window.h"
#include "phone_session.h"
#include "phonecam/core/audio_mixer.h"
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
constexpr UINT kCmdCheckCamera = 1012;
constexpr UINT kCmdSrcPhone = 1020;
constexpr UINT kCmdSrcRegion = 1021;
constexpr UINT kCmdStopAll = 1026;
constexpr UINT kCmdOptCursor = 1022;
constexpr UINT kCmdOptFill = 1023;
constexpr UINT kCmdOptFps15 = 1024;
constexpr UINT kCmdOptFps30 = 1025;
constexpr UINT kCmdMicPhone = 1030;
constexpr UINT kCmdMicPc = 1031;
constexpr UINT kCmdMicBoth = 1032;
constexpr UINT kCmdMicMute = 1033;
constexpr UINT kCmdPhoneVol0 = 1300;  // + index into kVolumes
constexpr UINT kCmdPcVol0 = 1320;
constexpr UINT kCmdLoop0 = 1340;      // + 0 = Windows default, 1.. = g_loop_devices[i-1]
constexpr int kVolumes[] = {0, 25, 50, 75, 100, 125, 150, 200};
constexpr int kHotkeyMute = 3;         // Ctrl+Alt+M
constexpr UINT kCmdSrcMonitor0 = 1100;  // + monitor index (up to 16)
constexpr UINT kCmdSrcWindow0 = 1200;   // + index into g_windows (up to 24)
constexpr UINT kMsgRunCommand = WM_APP + 3;  // lParam: std::function<void()>* (heap)
constexpr int kHotkeyPalette = 2;       // Ctrl+Win+Alt+P: command menu
constexpr int kHotkeyToggle = 1;        // Ctrl+Alt+P: phone <-> last desktop source
constexpr UINT_PTR kTipTimer = 1;
constexpr UINT_PTR kTrayRetryTimer = 2;
constexpr wchar_t kClass[] = L"PhoneCamTrayWindow";
constexpr wchar_t kMutex[] = L"Local\\PhoneCam.SingleInstance";

NOTIFYICONDATAW g_nid{};
HWND g_hwnd = nullptr;
phonecam::PhoneSession g_session;
phonecam::SessionOptions g_options;
phonecam::SettingsStore g_store;
phonecam::Settings g_settings;  // UI thread only
phonecam::SourceSpec g_source;           // current source (UI thread)
phonecam::SourceSpec g_last_desktop;     // what the hotkey returns to
std::vector<phonecam::WindowEntry> g_windows;  // snapshot taken when the menu opened
std::wstring g_source_problem;
std::vector<phonecam::AudioEndpoint> g_loop_devices;  // snapshot taken when the menu opened
HICON g_icon_normal = nullptr, g_icon_live = nullptr;
bool g_manual = false;          // connected by typed address instead of automatic search
// A new pairing that no phone has used yet. It replaces the stored one at the first handshake and
// is thrown away if the pairing window is closed before that.
std::optional<phonecam::Settings> g_pending_pairing;
std::uint64_t g_session_serial = 0;  // tells a late "connected" message of an old session apart
std::wstring g_fallback_note;        // why the session went back to the phone by itself
UINT g_taskbar_created = 0;
bool g_quitting = false;
bool g_hotkey_toggle = false, g_hotkey_mute = false, g_hotkey_palette = false;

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

void ApplyMic();

// Starts (or restarts) the session with the stored pairing. The preview window stays hidden unless asked.
bool StartSession(const std::string& manual_host, bool show_preview) {
  g_session.stop();
  std::optional<LinkConfig> cfg;
  const phonecam::Settings& pairing = g_pending_pairing ? *g_pending_pairing : g_settings;
  const auto key = phonecam::pair_key_of(pairing);
  if (key && pairing.pc_id) {
    cfg.emplace();
    cfg->key = *key;
    cfg->pc_id = *pairing.pc_id;
    cfg->phone_id = pairing.phone_id;
    cfg->manual_host = manual_host;
    cfg->last_host = pairing.last_host;
    cfg->port = pairing.last_port;
  }
  g_manual = cfg && !manual_host.empty();
  phonecam::SessionOptions opt = g_options;
  opt.show_preview = show_preview;
  HWND notify = g_hwnd;
  const std::uint64_t serial = ++g_session_serial;
  g_session.start(cfg, [notify, serial](const LinkConnected& c) {
    PostMessageW(notify, kMsgConnected, static_cast<WPARAM>(serial), reinterpret_cast<LPARAM>(new LinkConnected(c)));
  }, opt);
  g_source.generation = g_session.set_source(g_source);
  ApplyMic();
  return true;
}

std::wstring SourceName(const phonecam::SourceSpec& sp) {
  switch (sp.kind) {
    case phonecam::SourceKind::Phone: return L"phone";
    case phonecam::SourceKind::Monitor: return L"monitor " + std::to_wstring(sp.monitor + 1);
    case phonecam::SourceKind::Region: return L"a screen region";
    case phonecam::SourceKind::Window: return L"a window";
    case phonecam::SourceKind::Off: return L"nothing";
  }
  return L"";
}

std::wstring StatusLine() {
  const std::wstring graphics = g_session.graphics_problem();
  if (!graphics.empty()) return graphics;
  if (g_source.off()) return L"All streams stopped";
  if (g_source.desktop()) {
    if (!g_source_problem.empty()) return g_source_problem;
    return L"Desktop live: camera shows " + SourceName(g_source);
  }
  if (!g_fallback_note.empty()) return g_fallback_note;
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
    case LinkProblem::SendStalled: return L"Phone stopped reading; reconnecting...";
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
  if (g_pending_pairing) {  // the new phone proved it has the new key: now replace the old pairing
    g_settings.pc_id = g_pending_pairing->pc_id;
    g_settings.pc_name = g_pending_pairing->pc_name;
    g_settings.key_blob = g_pending_pairing->key_blob;
    g_settings.phone_id.reset();
    g_settings.phone_name.clear();
    g_pending_pairing.reset();
  }
  g_settings.last_host = c.host;
  g_settings.last_port = c.port;
  if (!g_settings.phone_id) g_settings.phone_id = c.phone_id;
  if (!c.phone_name.empty()) g_settings.phone_name = c.phone_name;
  g_store.save(g_settings);
}

// The pairing window was closed. Without a handshake the old pairing stays.
void CancelPendingPairing() {
  if (!g_pending_pairing || g_quitting) return;
  g_pending_pairing.reset();
  StartSession({}, false);
}

void DoPair(HWND owner) {
  phonecam::Settings pending = g_settings;
  const auto info = phonecam::create_pairing(pending);
  if (!info) {
    MessageBoxW(owner, L"Could not create a pairing key. Windows refused to protect it for your account.", L"PhoneCam", MB_ICONERROR);
    return;
  }
  g_pending_pairing = std::move(pending);
  StartSession({}, false);
  phonecam::show_pair_window(owner, phonecam::make_pairing_uri(*info), PairStatusLine, CancelPendingPairing);
}

void DoForget(HWND owner) {
  if (MessageBoxW(owner, L"Forget the paired phone? You will need to scan a new QR code.", L"PhoneCam",
                  MB_YESNO | MB_ICONQUESTION) != IDYES) {
    return;
  }
  g_pending_pairing.reset();
  phonecam::close_pair_window();
  phonecam::clear_pairing(g_settings);
  g_store.save(g_settings);
  StartSession({}, false);  // keeps the camera (and a desktop source) alive without a phone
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


void UpdateTipNow();

HICON MakeDotIcon(COLORREF color) {
  const int n = GetSystemMetrics(SM_CXSMICON);
  HDC screen = GetDC(nullptr);
  HDC dc = CreateCompatibleDC(screen);
  HBITMAP colour = CreateCompatibleBitmap(screen, n, n);
  HBITMAP mask = CreateBitmap(n, n, 1, 1, nullptr);
  ReleaseDC(nullptr, screen);
  HGDIOBJ old = SelectObject(dc, colour);
  RECT all{0, 0, n, n};
  HBRUSH black = CreateSolidBrush(RGB(0, 0, 0));
  FillRect(dc, &all, black);
  DeleteObject(black);
  HBRUSH b = CreateSolidBrush(color);
  HGDIOBJ ob = SelectObject(dc, b);
  HPEN pen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
  HGDIOBJ op = SelectObject(dc, pen);
  Ellipse(dc, 1, 1, n - 1, n - 1);
  SelectObject(dc, op);
  DeleteObject(pen);
  SelectObject(dc, ob);
  DeleteObject(b);
  // Mask: 0 = opaque (the circle), 1 = transparent.
  SelectObject(dc, mask);
  FillRect(dc, &all, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
  HGDIOBJ obr = SelectObject(dc, GetStockObject(BLACK_BRUSH));
  Ellipse(dc, 1, 1, n - 1, n - 1);
  SelectObject(dc, obr);
  SelectObject(dc, old);
  DeleteDC(dc);
  ICONINFO ii{TRUE, 0, 0, mask, colour};
  HICON icon = CreateIconIndirect(&ii);
  DeleteObject(colour);
  DeleteObject(mask);
  return icon;
}

void SaveSource() {
  switch (g_source.kind) {
    case phonecam::SourceKind::Monitor:
      g_settings.source = "monitor";
      g_settings.source_monitor = g_source.monitor;
      break;
    case phonecam::SourceKind::Region:
      g_settings.source = "region";
      g_settings.source_monitor = g_source.monitor;
      g_settings.source_region = g_source.region;
      break;
    default: g_settings.source = "phone"; break;  // a window is never remembered
  }
  g_settings.desktop_cursor = g_source.cursor;
  g_settings.desktop_fill = g_source.fill;
  g_settings.desktop_fps = g_source.fps;
  g_store.save(g_settings);
}

void RefreshIndicator(const phonecam::SourceStatus& st) {
  if (!g_source.desktop()) {
    phonecam::hide_live_indicator();
    return;
  }
  phonecam::IRect area = st.screen;
  if (g_source.kind == phonecam::SourceKind::Window && IsWindow(g_source.window)) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(g_source.window, MONITOR_DEFAULTTONEAREST), &mi)) {
      area = {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
    }
  }
  if (area.width() > 0) phonecam::show_live_indicator(area);  // no-op when nothing changed: no flicker
}

void ApplyTrayIcon() {
  const bool live = g_source.desktop();
  g_nid.hIcon = live ? g_icon_live : g_icon_normal;
  g_nid.uFlags = NIF_ICON;
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

// Switches what the camera shows. The camera itself stays open and keeps its size, so apps never notice.
void SetSource(const phonecam::SourceSpec& sp, bool remember = true) {
  g_source = sp;
  if (sp.desktop()) g_last_desktop = sp;
  g_source_problem.clear();
  g_fallback_note.clear();
  g_source.generation = g_session.set_source(g_source);
  if (remember) SaveSource();
  if (!sp.desktop()) phonecam::hide_live_indicator();
  ApplyTrayIcon();
  UpdateTipNow();
}

// Called every 500 ms: picks up problems (window closed, monitor unplugged) and keeps the indicator in step.
void PollSource() {
  const phonecam::SourceStatus st = g_session.source_status();
  // A status that answers an older request says nothing about what the camera shows now.
  if (st.generation != g_source.generation) return;
  bool changed = false;
  if (st.fell_back && g_source.desktop()) {  // e.g. the captured window was closed
    g_source.kind = phonecam::SourceKind::Phone;
    g_fallback_note = st.problem;
    SaveSource();
    changed = true;
  }
  const std::wstring problem = g_source.desktop() ? st.problem : std::wstring();
  if (problem != g_source_problem) {
    g_source_problem = problem;
    changed = true;
  }
  if (changed || g_source.desktop()) RefreshIndicator(st);
  if (changed) {
    ApplyTrayIcon();
    UpdateTipNow();
  }
}

void PickRegion() {
  phonecam::IRect dragged;
  if (!phonecam::pick_region(&dragged)) return;
  const auto mons = phonecam::list_monitors();
  std::vector<phonecam::IRect> rects;
  for (const auto& m : mons) rects.push_back(m.rect);
  const auto r = phonecam::region_on_monitor(dragged, rects);
  if (!r) {
    MessageBoxW(g_hwnd, L"That area is too small or outside the screens. Drag a bigger rectangle.", L"PhoneCam", MB_ICONINFORMATION);
    return;
  }
  phonecam::SourceSpec sp = g_source;
  sp.kind = phonecam::SourceKind::Region;
  sp.monitor = r->monitor;
  sp.region = r->local;
  SetSource(sp);
}

void ToggleSourceHotkey() {
  if (g_source.off()) {
    phonecam::SourceSpec sp = g_source;
    sp.kind = phonecam::SourceKind::Phone;
    SetSource(sp);
  } else if (g_source.desktop()) {
    phonecam::SourceSpec sp = g_source;
    sp.kind = phonecam::SourceKind::Phone;
    SetSource(sp);
  } else if (g_last_desktop.desktop() && (g_last_desktop.kind != phonecam::SourceKind::Window || IsWindow(g_last_desktop.window))) {
    g_last_desktop.cursor = g_source.cursor;
    g_last_desktop.fill = g_source.fill;
    g_last_desktop.fps = g_source.fps;
    SetSource(g_last_desktop);
  } else {
    phonecam::SourceSpec sp = g_source;
    sp.kind = phonecam::SourceKind::Monitor;
    sp.monitor = 0;
    SetSource(sp);
  }
}


void ChooseOption(UINT cmd);


phonecam::MicMode CurrentMode() { return phonecam::mic_mode_from_name(g_settings.mic_mode); }

void ApplyMic() {
  phonecam::PhoneSession::MicConfig c;
  c.mode = CurrentMode();
  c.phone_gain_pct = g_settings.phone_gain_pct;
  c.pc_gain_pct = g_settings.pc_gain_pct;
  c.mute = g_settings.mic_mute;
  c.loopback_id = Widen(g_settings.loopback_id);
  g_session.set_mic(c);
}

// True when the meeting probably plays on the very device we capture, which would echo it back to the others.
bool EchoLikely() {
  if (CurrentMode() == phonecam::MicMode::Phone) return false;
  if (g_settings.loopback_id.empty()) return true;  // the Windows default is where meetings play
  return Widen(g_settings.loopback_id) == phonecam::default_render_id();
}

void WarnEcho(HWND owner) {
  MessageBoxW(owner,
              L"PC sound sends what the chosen output device plays into your microphone.\n\n"
              L"Careful: if your meeting (Zoom, Meet, Teams...) plays the other people's voices on that same "
              L"device, they will hear themselves back, which is an echo.\n\n"
              L"To avoid it, play the meeting on headphones or another output device than the one chosen under "
              L"\"PC sound from\" in the tray menu (in Windows: Settings > Sound > Volume mixer, or the app's own "
              L"speaker setting), and choose that other device here only for the music or video you want to share.",
              L"PhoneCam: echo warning", MB_ICONWARNING);
}

void SetMicMode(phonecam::MicMode m, HWND owner) {
  const bool was_pc = CurrentMode() != phonecam::MicMode::Phone;
  g_settings.mic_mode = phonecam::mic_mode_name(m);
  g_store.save(g_settings);
  ApplyMic();
  if (m != phonecam::MicMode::Phone && !was_pc) WarnEcho(owner);
}

void ToggleMute() {
  g_settings.mic_mute = !g_settings.mic_mute;
  g_store.save(g_settings);
  ApplyMic();
  UpdateTipNow();
}

void SetGain(bool phone, int pct) {
  (phone ? g_settings.phone_gain_pct : g_settings.pc_gain_pct) = pct;
  g_store.save(g_settings);
  ApplyMic();
}

void SetLoopDevice(std::size_t index) {  // 0 = default
  if (index == 0) {
    g_settings.loopback_id.clear();
    g_settings.loopback_name.clear();
  } else if (index - 1 < g_loop_devices.size()) {
    g_settings.loopback_id = Narrow(g_loop_devices[index - 1].id);  // ids are ASCII
    g_settings.loopback_name = phonecam::to_utf8(g_loop_devices[index - 1].name);
  }
  g_store.save(g_settings);
  ApplyMic();
}

std::wstring VolumeLabel(const wchar_t* what, int pct) { return std::wstring(what) + L": " + std::to_wstring(pct) + L"%"; }

void AppendMicMenu(HMENU menu) {
  using phonecam::MicMode;
  const MicMode mode = CurrentMode();
  HMENU sub = CreatePopupMenu();
  AppendMenuW(sub, MF_STRING | (mode == MicMode::Phone ? MF_CHECKED : 0), kCmdMicPhone, L"Phone microphone");
  AppendMenuW(sub, MF_STRING | (mode == MicMode::PcSound ? MF_CHECKED : 0), kCmdMicPc, L"PC sound only");
  AppendMenuW(sub, MF_STRING | (mode == MicMode::Both ? MF_CHECKED : 0), kCmdMicBoth, L"Phone microphone + PC sound (mixed)");
  AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(sub, MF_STRING | (g_settings.mic_mute ? MF_CHECKED : 0), kCmdMicMute,
              g_hotkey_mute ? L"Mute microphone   (Ctrl+Alt+M)" : L"Mute microphone   (hotkey unavailable)");
  AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
  for (int pass = 0; pass < 2; ++pass) {
    HMENU vol = CreatePopupMenu();
    const int cur = pass == 0 ? g_settings.phone_gain_pct : g_settings.pc_gain_pct;
    for (int i = 0; i < 8; ++i) {
      AppendMenuW(vol, MF_STRING | (cur == kVolumes[i] ? MF_CHECKED : 0), (pass == 0 ? kCmdPhoneVol0 : kCmdPcVol0) + i,
                  (std::to_wstring(kVolumes[i]) + L"%").c_str());
    }
    AppendMenuW(sub, MF_POPUP, reinterpret_cast<UINT_PTR>(vol), VolumeLabel(pass == 0 ? L"Phone volume" : L"PC sound volume", cur).c_str());
  }
  // The output device whose sound is captured. VB-CABLE is never offered.
  HMENU dev = CreatePopupMenu();
  g_loop_devices = phonecam::list_loopback_candidates();
  AppendMenuW(dev, MF_STRING | (g_settings.loopback_id.empty() ? MF_CHECKED : 0), kCmdLoop0, L"Windows default output");
  for (std::size_t i = 0; i < g_loop_devices.size() && i < 16; ++i) {
    AppendMenuW(dev, MF_STRING | (Narrow(g_loop_devices[i].id) == g_settings.loopback_id ? MF_CHECKED : 0),
                kCmdLoop0 + 1 + static_cast<UINT>(i), g_loop_devices[i].name.c_str());
  }
  AppendMenuW(sub, MF_POPUP, reinterpret_cast<UINT_PTR>(dev), L"PC sound from");
  if (EchoLikely()) {
    AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, L"Echo risk: the meeting may play on this device.");
    AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, L"Play the meeting on headphones or another output.");
  }
  std::wstring label = std::wstring(L"Microphone source: ") + (mode == MicMode::Phone ? L"phone" : mode == MicMode::PcSound ? L"PC sound" : L"phone + PC") +
                       (g_settings.mic_mute ? L" (muted)" : L"");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), label.c_str());
}

void StopAll() {
  phonecam::SourceSpec sp = g_source;
  sp.kind = phonecam::SourceKind::Off;
  SetSource(sp, false);  // not remembered: the next start is the phone again
}

// The command menu (Ctrl+Win+Alt+P): everything useful during a stream, searchable by typing.
void ShowCommandMenu() {
  using phonecam::PaletteCommand;
  using phonecam::SourceKind;
  std::vector<PaletteCommand> cmds;
  auto src = [](SourceKind k, int monitor = 0, HWND w = nullptr) {
    return [k, monitor, w] {
      phonecam::SourceSpec sp = g_source;
      sp.kind = k;
      sp.monitor = monitor;
      sp.window = w;
      SetSource(sp, k != SourceKind::Window);
    };
  };
  cmds.push_back({g_source.kind == SourceKind::Phone ? L"Phone camera (current)" : L"Phone camera", src(SourceKind::Phone)});
  const auto mons = phonecam::list_monitors();
  for (std::size_t i = 0; i < mons.size() && i < 16; ++i) {
    cmds.push_back({L"Desktop: Monitor " + std::to_wstring(i + 1) + L" (" + std::to_wstring(mons[i].rect.width()) + L"x" +
                        std::to_wstring(mons[i].rect.height()) + L")" + (mons[i].primary ? L" - main" : L""),
                    src(SourceKind::Monitor, static_cast<int>(i))});
  }
  cmds.push_back({L"Desktop: Screen region...", [] { PickRegion(); }});
  if (phonecam::WindowCapture::supported()) {
    for (const auto& w : phonecam::list_capturable_windows(24)) {
      std::wstring t = w.title.size() > 70 ? w.title.substr(0, 67) + L"..." : w.title;
      cmds.push_back({L"Window: " + t, src(SourceKind::Window, 0, w.hwnd)});
    }
  }
  if (!g_source.off()) cmds.push_back({L"Stop all streams (camera and desktop)", [] { StopAll(); }});
  cmds.push_back({g_source.cursor ? L"Hide mouse pointer in the desktop picture" : L"Show mouse pointer in the desktop picture",
                  [] { ChooseOption(kCmdOptCursor); }});
  cmds.push_back({g_source.fill ? L"Desktop picture: fit with bars" : L"Desktop picture: fill (crop)", [] { ChooseOption(kCmdOptFill); }});
  cmds.push_back({g_source.fps == 30 ? L"Desktop 15 fps (saves power)" : L"Desktop 30 fps", [] { ChooseOption(g_source.fps == 30 ? kCmdOptFps15 : kCmdOptFps30); }});
  cmds.push_back({g_settings.mic_mute ? L"Unmute microphone" : L"Mute microphone", [] { ToggleMute(); }});
  cmds.push_back({L"Microphone: phone only", [] { SetMicMode(phonecam::MicMode::Phone, g_hwnd); }});
  cmds.push_back({L"Microphone: PC sound only", [] { SetMicMode(phonecam::MicMode::PcSound, g_hwnd); }});
  cmds.push_back({L"Microphone: phone + PC sound (both)", [] { SetMicMode(phonecam::MicMode::Both, g_hwnd); }});
  cmds.push_back({L"Show phone preview window", [] { g_session.show_preview(); }});
  cmds.push_back({L"Sound later (+10 ms)", [] { ChangeSync(10, false); }});
  cmds.push_back({L"Sound earlier (-10 ms)", [] { ChangeSync(-10, false); }});
  cmds.push_back({L"Quit PhoneCam", [] { DestroyWindow(g_hwnd); }});
  phonecam::show_command_palette(g_hwnd, kMsgRunCommand, std::move(cmds));
}

void AppendSourceMenu(HMENU menu) {
  using phonecam::SourceKind;
  HMENU sub = CreatePopupMenu();
  AppendMenuW(sub, MF_STRING | (g_source.kind == SourceKind::Phone ? MF_CHECKED : 0), kCmdSrcPhone, L"Phone camera");
  AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
  const auto mons = phonecam::list_monitors();
  for (std::size_t i = 0; i < mons.size() && i < 16; ++i) {
    std::wstring t = L"Monitor " + std::to_wstring(i + 1) + L" (" + std::to_wstring(mons[i].rect.width()) + L"x" +
                     std::to_wstring(mons[i].rect.height()) + L")" + (mons[i].primary ? L" - main" : L"");
    AppendMenuW(sub, MF_STRING | (g_source.kind == SourceKind::Monitor && g_source.monitor == static_cast<int>(i) ? MF_CHECKED : 0),
                kCmdSrcMonitor0 + static_cast<UINT>(i), t.c_str());
  }
  AppendMenuW(sub, MF_STRING | (g_source.kind == SourceKind::Region ? MF_CHECKED : 0), kCmdSrcRegion, L"Screen region...");
  g_windows = phonecam::list_capturable_windows(24);
  HMENU wins = CreatePopupMenu();
  if (!phonecam::WindowCapture::supported()) {
    AppendMenuW(wins, MF_STRING | MF_GRAYED, 0, L"Needs Windows 10 version 1903 or newer");
  } else if (g_windows.empty()) {
    AppendMenuW(wins, MF_STRING | MF_GRAYED, 0, L"No windows found");
  } else {
    for (std::size_t i = 0; i < g_windows.size(); ++i) {
      std::wstring t = g_windows[i].title;
      if (t.size() > 60) t = t.substr(0, 57) + L"...";
      for (std::size_t k = 0; k < t.size(); ++k) if (t[k] == L'&') { t.insert(k, 1, L'&'); ++k; }
      AppendMenuW(wins, MF_STRING | (g_source.kind == SourceKind::Window && g_source.window == g_windows[i].hwnd ? MF_CHECKED : 0),
                  kCmdSrcWindow0 + static_cast<UINT>(i), t.c_str());
    }
  }
  AppendMenuW(sub, MF_POPUP, reinterpret_cast<UINT_PTR>(wins), L"Window");
  AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(sub, MF_STRING | (g_source.off() ? MF_CHECKED : 0), kCmdStopAll, L"Stop all streams");
  AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(sub, MF_STRING | (g_source.cursor ? MF_CHECKED : 0), kCmdOptCursor, L"Show mouse pointer");
  AppendMenuW(sub, MF_STRING | (g_source.fill ? MF_CHECKED : 0), kCmdOptFill, L"Fill the picture (crop) instead of fitting");
  AppendMenuW(sub, MF_STRING | (g_source.fps == 15 ? MF_CHECKED : 0), kCmdOptFps15, L"Desktop 15 fps (saves power)");
  AppendMenuW(sub, MF_STRING | (g_source.fps == 30 ? MF_CHECKED : 0), kCmdOptFps30, L"Desktop 30 fps");
  AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(sub, MF_STRING | MF_GRAYED, 0,
              g_hotkey_toggle ? L"Ctrl+Alt+P: phone <-> desktop" : L"Ctrl+Alt+P: phone <-> desktop (hotkey unavailable)");
  AppendMenuW(sub, MF_STRING | MF_GRAYED, 0,
              g_hotkey_palette ? L"Ctrl+Win+Alt+P: command menu" : L"Ctrl+Win+Alt+P: command menu (hotkey unavailable)");
  const std::wstring label = L"Camera source: " + (g_source.off() ? std::wstring(L"stopped") : g_source.desktop() ? SourceName(g_source) : std::wstring(L"phone"));
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), label.c_str());
}

void ChooseOption(UINT cmd) {
  phonecam::SourceSpec sp = g_source;
  if (cmd == kCmdOptCursor) sp.cursor = !sp.cursor;
  if (cmd == kCmdOptFill) sp.fill = !sp.fill;
  if (cmd == kCmdOptFps15) sp.fps = 15;
  if (cmd == kCmdOptFps30) sp.fps = 30;
  SetSource(sp);
}

// Adds the icon; if Explorer is not ready (early in logon) a timer tries again.
void AddTrayIcon(HWND hwnd) {
  if (!g_icon_normal) {
    g_icon_normal = LoadIconW(nullptr, IDI_APPLICATION);
    g_icon_live = MakeDotIcon(RGB(214, 43, 43));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uCallbackMessage = kTrayMsg;
    wcscpy_s(g_nid.szTip, L"PhoneCam");
  }
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  g_nid.hIcon = g_source.desktop() ? g_icon_live : g_icon_normal;
  if (Shell_NotifyIconW(NIM_ADD, &g_nid) || Shell_NotifyIconW(NIM_MODIFY, &g_nid)) {
    KillTimer(hwnd, kTrayRetryTimer);
  } else {
    SetTimer(hwnd, kTrayRetryTimer, 2000, nullptr);
  }
}

void UpdateTipNow() {
  const std::wstring tip = L"PhoneCam: " + StatusLine() + (g_settings.mic_mute ? L" (mic muted)" : L"");
  if (tip == g_nid.szTip) return;
  wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);
  g_nid.uFlags = NIF_TIP;
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void UpdateTip() { UpdateTipNow(); }

void ShowMenu(HWND hwnd) {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, StatusLine().c_str());
  AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
              phonecam::camera_installed() ? L"Camera: installed" : L"Camera: NOT installed - run register.cmd");
  AppendMenuW(menu, MF_STRING, kCmdCheckCamera, L"Check camera...");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendSourceMenu(menu);
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kCmdPair, g_settings.paired() ? L"Pair a new phone..." : L"Pair phone...");
  if (g_settings.paired()) AppendMenuW(menu, MF_STRING, kCmdForget, L"Forget pairing");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMicMenu(menu);
  {
    const auto mic = phonecam::check_mic_setup();
    const std::wstring unsupported = g_session.audio_status().format_problem;
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                unsupported.empty() ? MicLine(mic.result.state).c_str() : (L"Microphone: " + unsupported).c_str());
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
  AppendMenuW(menu, MF_STRING, kCmdPreview, L"Show phone preview");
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
  if (g_taskbar_created && msg == g_taskbar_created) {  // Explorer restarted: the icon is gone
    AddTrayIcon(hwnd);
    UpdateTipNow();
    return 0;
  }
  switch (msg) {
    case WM_CREATE:
      g_hwnd = hwnd;
      AddTrayIcon(hwnd);
      SetTimer(hwnd, kTipTimer, 500, nullptr);
      g_hotkey_toggle = RegisterHotKey(hwnd, kHotkeyToggle, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P') != 0;
      g_hotkey_mute = RegisterHotKey(hwnd, kHotkeyMute, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M') != 0;
      g_hotkey_palette = RegisterHotKey(hwnd, kHotkeyPalette, MOD_CONTROL | MOD_ALT | MOD_WIN | MOD_NOREPEAT, 'P') != 0;
      return 0;
    case WM_TIMER:
      if (wp == kTipTimer) {
        PollSource();
        UpdateTip();
      }
      if (wp == kTrayRetryTimer) AddTrayIcon(hwnd);
      return 0;
    case WM_HOTKEY:
      if (wp == kHotkeyToggle) ToggleSourceHotkey();
      if (wp == kHotkeyPalette) ShowCommandMenu();
      if (wp == kHotkeyMute) ToggleMute();
      return 0;
    case kMsgRunCommand: {
      std::unique_ptr<std::function<void()>> fn(reinterpret_cast<std::function<void()>*>(lp));
      if (*fn) (*fn)();
      return 0;
    }
    case kTrayMsg:
      if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) ShowMenu(hwnd);
      if (LOWORD(lp) == WM_LBUTTONDBLCLK && !g_settings.paired()) DoPair(hwnd);
      return 0;
    case kMsgConnected: {
      std::unique_ptr<LinkConnected> c(reinterpret_cast<LinkConnected*>(lp));
      if (static_cast<std::uint64_t>(wp) == g_session_serial) SavePairingEvent(*c);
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
        case kCmdCheckCamera: phonecam::run_camera_check(); break;
        case kCmdMicSetup: MicGuide(hwnd); break;
        case kCmdSyncLater: ChangeSync(10, false); break;
        case kCmdSyncEarlier: ChangeSync(-10, false); break;
        case kCmdSyncReset: ChangeSync(0, true); break;
        case kCmdSrcPhone: {
          phonecam::SourceSpec sp = g_source;
          sp.kind = phonecam::SourceKind::Phone;
          SetSource(sp);
          break;
        }
        case kCmdSrcRegion: PickRegion(); break;
        case kCmdStopAll: StopAll(); break;
        case kCmdMicPhone: SetMicMode(phonecam::MicMode::Phone, hwnd); break;
        case kCmdMicPc: SetMicMode(phonecam::MicMode::PcSound, hwnd); break;
        case kCmdMicBoth: SetMicMode(phonecam::MicMode::Both, hwnd); break;
        case kCmdMicMute: ToggleMute(); break;
        case kCmdOptCursor: case kCmdOptFill: case kCmdOptFps15: case kCmdOptFps30: ChooseOption(LOWORD(wp)); break;
        default:
          if (LOWORD(wp) >= kCmdPhoneVol0 && LOWORD(wp) < kCmdPhoneVol0 + 8) {
            SetGain(true, kVolumes[LOWORD(wp) - kCmdPhoneVol0]);
          } else if (LOWORD(wp) >= kCmdPcVol0 && LOWORD(wp) < kCmdPcVol0 + 8) {
            SetGain(false, kVolumes[LOWORD(wp) - kCmdPcVol0]);
          } else if (LOWORD(wp) >= kCmdLoop0 && LOWORD(wp) < kCmdLoop0 + 17) {
            SetLoopDevice(LOWORD(wp) - kCmdLoop0);
          } else if (LOWORD(wp) >= kCmdSrcMonitor0 && LOWORD(wp) < kCmdSrcMonitor0 + 16) {
            phonecam::SourceSpec sp = g_source;
            sp.kind = phonecam::SourceKind::Monitor;
            sp.monitor = LOWORD(wp) - kCmdSrcMonitor0;
            SetSource(sp);
          } else if (LOWORD(wp) >= kCmdSrcWindow0 && LOWORD(wp) < kCmdSrcWindow0 + 24) {
            const std::size_t i = LOWORD(wp) - kCmdSrcWindow0;
            if (i < g_windows.size() && IsWindow(g_windows[i].hwnd)) {
              phonecam::SourceSpec sp = g_source;
              sp.kind = phonecam::SourceKind::Window;
              sp.window = g_windows[i].hwnd;
              SetSource(sp);
            }
          }
          break;
      }
      return 0;
    case WM_DESTROY:
      g_quitting = true;
      KillTimer(hwnd, kTipTimer);
      KillTimer(hwnd, kTrayRetryTimer);
      UnregisterHotKey(hwnd, kHotkeyToggle);
      UnregisterHotKey(hwnd, kHotkeyPalette);
      UnregisterHotKey(hwnd, kHotkeyMute);
      phonecam::close_command_palette();
      phonecam::hide_live_indicator();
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
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    MessageBoxW(nullptr, L"PhoneCam is already running. Right-click its icon next to the clock.", L"PhoneCam",
                MB_ICONINFORMATION | MB_SETFOREGROUND);
    return 0;
  }

  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // audio endpoint queries on the UI thread
  bool settings_damaged = false;
  g_settings = g_store.load(&settings_damaged);
  g_options.audio_offset_ms = g_settings.audio_offset_ms;

  WNDCLASSW wc{};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassW(&wc);
  g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
  // A hidden top-level window for tray and hotkey messages. Not message-only: those never hear the
  // TaskbarCreated broadcast.
  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"PhoneCam", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
  if (!hwnd) return 1;
  ChangeWindowMessageFilterEx(hwnd, g_taskbar_created, MSGFLT_ALLOW, nullptr);  // in case we run elevated
  if (settings_damaged) {  // once: the next save replaces the damaged file
    NOTIFYICONDATAW balloon = g_nid;
    balloon.uFlags = NIF_INFO;
    balloon.dwInfoFlags = NIIF_WARNING;
    wcscpy_s(balloon.szInfoTitle, L"PhoneCam settings");
    wcscpy_s(balloon.szInfo, g_settings.paired()
                                 ? L"The settings file was damaged. The last good copy is in use."
                                 : L"The settings file was damaged and there is no good copy. Pair the phone again.");
    Shell_NotifyIconW(NIM_MODIFY, &balloon);
  }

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
  // The session also runs unpaired, so the desktop source and the camera work with no phone at all.
  g_source.cursor = g_settings.desktop_cursor;
  g_source.fill = g_settings.desktop_fill;
  g_source.fps = g_settings.desktop_fps;
  if (g_settings.source == "monitor") {
    g_source.kind = phonecam::SourceKind::Monitor;
    g_source.monitor = g_settings.source_monitor;
  } else if (g_settings.source == "region") {
    g_source.kind = phonecam::SourceKind::Region;
    g_source.monitor = g_settings.source_monitor;
    g_source.region = g_settings.source_region;
  }
  if (g_source.desktop()) g_last_desktop = g_source;
  StartSession(manual, !manual.empty());
  ApplyTrayIcon();

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CloseHandle(mutex);
  CoUninitialize();
  return static_cast<int>(msg.wParam);
}
