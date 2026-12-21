// SPDX-License-Identifier: MIT
#include "phone_session.h"

#include <d3d11.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <iomanip>
#include <memory>
#include <sstream>

#include "../platform/common/clock.h"
#include "../platform/audio/audio_devices.h"
#include "../platform/audio/wasapi_loopback.h"
#include "phonecam/core/audio_mixer.h"
#include "../platform/audio/wasapi_render.h"
#include "../platform/capture/desktop_capture.h"
#include "../platform/capture/monitors.h"
#include "../platform/capture/window_capture.h"
#include "../platform/common/capture_exclusion.h"
#include "../platform/decode/h264_decoder.h"
#include "../platform/link/phone_link.h"
#include "../platform/output/camera_output.h"
#include "../platform/render/frame_converter.h"
#include "../platform/render/preview_renderer.h"
#include "phonecam/core/audio_jitter.h"
#include "phonecam/core/av_sync.h"
#include "phonecam/core/stats.h"

namespace phonecam {
namespace {

constexpr wchar_t kPreviewClass[] = L"PhoneCamPreviewWindow";
constexpr UINT kMsgShow = WM_APP + 10;

LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_SIZE: {
      auto* r = reinterpret_cast<PreviewRenderer*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
      if (r && wp != SIZE_MINIMIZED) r->resize(LOWORD(lp), HIWORD(lp));
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_CLOSE:  // closing the preview only hides it; the camera keeps running
      ShowWindow(hwnd, SW_HIDE);
      return 0;
    case kMsgShow:
      ShowWindow(hwnd, SW_SHOWNORMAL);
      ShowWindow(hwnd, SW_RESTORE);
      SetForegroundWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

bool create_device(ComPtr<ID3D11Device>& dev) {
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                      D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
  const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 4,
                                 D3D11_SDK_VERSION, dev.Put(), nullptr, nullptr);
  if (hr == E_INVALIDARG) {  // Windows 10 before the 11.1 runtime update
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels + 1, 3,
                           D3D11_SDK_VERSION, dev.Put(), nullptr, nullptr);
  }
  return SUCCEEDED(hr);
}

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// Set when the phone sends audio in a format that is not played.
std::wstring format_problem(const LinkSnapshot& link) {
  if (!link.caps || audio_format_supported(*link.caps)) return {};
  return L"phone audio format not supported: " + std::to_wstring(link.caps->audio_rate) + L" Hz, " +
         std::to_wstring(link.caps->audio_channels) + L" channels";
}

std::wstring audio_line(bool open, const std::wstring& problem, const AudioJitterStats& js,
                        const LinkSnapshot& link) {
  std::wostringstream o;
  o << std::fixed << std::setprecision(0);
  if (const std::wstring unsupported = format_problem(link); !unsupported.empty()) {
    o << L"microphone: " << unsupported;
  } else if (!open) {
    o << L"microphone: not playing (" << problem << L")";
  } else if (link.state != LinkState::Connected || link.audio_per_s < 1) {
    o << L"microphone: virtual cable open, waiting for audio";
  } else {
    o << L"microphone: playing, delay " << js.fill_ms << L" ms (target " << js.target_ms << L"), underruns "
      << js.underruns << L", trimmed " << js.drops;
  }
  return o.str();
}

std::wstring bar(float linear) {
  const int n = static_cast<int>(level_to_bar(linear) * 12.0f + 0.5f);
  return std::wstring(static_cast<std::size_t>(n), L'\u2588') + std::wstring(static_cast<std::size_t>(12 - n), L'\u2591');
}

const wchar_t* mode_text(MicMode m) {
  switch (m) {
    case MicMode::PcSound: return L"PC sound";
    case MicMode::Both: return L"phone + PC sound";
    case MicMode::Phone: break;
  }
  return L"phone";
}

bool default_speaker_is_cable() {
  const std::wstring id = default_render_id();
  if (id.empty()) return false;
  for (const auto& e : list_audio_endpoints(false)) {
    if (e.id == id) return is_vb_cable_name(to_utf8(e.name));
  }
  return false;
}

std::wstring meter_line(MicMode mode, bool mute, const MixerLevels& l, const std::wstring& loop_problem) {
  std::wostringstream o;
  o << L"mic source: " << mode_text(mode) << (mute ? L" (muted)" : L"") << L"\n";
  o << L"levels   phone " << bar(l.phone) << L"   PC " << bar(l.pc) << L"   out " << bar(l.out) << (l.limiting ? L" limiting" : L"");
  if (l.pc_dropped) o << L"   PC audio trimmed " << l.pc_dropped;
  if (!loop_problem.empty()) o << L"\n" << loop_problem;
  return o.str();
}

const wchar_t* problem_text(LinkProblem p) {
  switch (p) {
    case LinkProblem::WrongKey: return L"the phone does not share this PC's key. Pair the phone again.";
    case LinkProblem::PhoneRefused: return L"the phone refused this PC. It may be paired with another PC. Pair again.";
    case LinkProblem::OtherPhone: return L"another phone answered; this PC is paired with a different phone.";
    case LinkProblem::ProtocolError: return L"the connection was broken by invalid data.";
    case LinkProblem::SendStalled: return L"the phone stopped reading.";
    case LinkProblem::Internal: return L"an internal error broke the connection.";
    case LinkProblem::None: break;
  }
  return L"";
}

struct Overlay {
  std::wstring text(const std::wstring& host, const LinkSnapshot& link, bool hardware,
                    const wchar_t* decoder_error, double shown_fps, double recv_screen_avg_ms,
                    double recv_screen_max_ms, double enc_screen_avg_ms, double enc_screen_max_ms,
                    bool have_frame, const std::wstring& camera_line,
                    const std::wstring& audio_line) const {
    std::wostringstream o;
    o << std::fixed << std::setprecision(1);
    o << L"PhoneCam preview   " << (hardware ? L"[hardware decode]" : L"[software decode]") << L"\n";
    if (link.state == LinkState::Connected) {
      o << L"phone " << host << L"   connected, encrypted\n";
    } else {
      o << L"searching for the paired phone (open the app, tap Start streaming)...\n";
      if (link.problem != LinkProblem::None) o << L"problem: " << problem_text(link.problem) << L"\n";
    }
    if (link.caps && !link.caps->has_video) {
      o << L"voice only: the phone sends sound, no picture\n";
    } else if (link.caps) {
      o << L"requested " << link.caps->width << L"x" << link.caps->height << L" @" << link.caps->fps
        << L" fps, " << link.caps->bitrate / 1e6 << L" Mbit/s\n";
    }
    if (link.state == LinkState::Connected) {
      o << L"received  " << link.video_fps << L" fps, " << link.video_mbps << L" Mbit/s, audio "
        << link.audio_per_s << L"/s\n";
      o << L"shown     " << shown_fps << L" fps, dropped " << link.dropped_au << L" access units\n";
      if (have_frame) {
        o << L"delay     receive -> screen " << recv_screen_avg_ms << L" ms avg, "
          << recv_screen_max_ms << L" max\n";
        if (link.clock_ready) {
          o << L"          encoder -> screen " << enc_screen_avg_ms << L" ms avg, "
            << enc_screen_max_ms << L" max (network RTT " << link.rtt_us / 1000.0 << L" ms)\n";
        } else {
          o << L"          encoder -> screen: measuring clock offset...\n";
        }
      }
    }
    if (!camera_line.empty()) o << camera_line << L"\n";
    if (!audio_line.empty()) o << audio_line << L"\n";
    if (decoder_error && *decoder_error) o << L"decoder: " << decoder_error << L"\n";
    return o.str();
  }
};

}  // namespace

PhoneSession::AudioStatus PhoneSession::audio_status() {
  std::lock_guard<std::mutex> lk(status_mu_);
  return audio_;
}

std::uint64_t PhoneSession::set_source(const SourceSpec& spec) {
  std::uint64_t generation;
  {
    std::lock_guard<std::mutex> lk(src_mu_);
    pending_src_ = spec;
    generation = pending_src_.generation = ++generation_;
  }
  src_dirty_ = true;
  return generation;
}

std::wstring PhoneSession::graphics_problem() {
  std::lock_guard<std::mutex> lk(status_mu_);
  return graphics_problem_;
}

void PhoneSession::set_mic(const MicConfig& c) {
  {
    std::lock_guard<std::mutex> lk(mic_mu_);
    mic_cfg_ = c;
  }
  mic_dirty_ = true;
}

PhoneSession::MicLevels PhoneSession::mic_levels() {
  std::lock_guard<std::mutex> lk(status_mu_);
  return mic_levels_;
}

SourceStatus PhoneSession::source_status() {
  std::lock_guard<std::mutex> lk(src_mu_);
  return src_status_;
}

LinkSnapshot PhoneSession::status() {
  std::lock_guard<std::mutex> lk(status_mu_);
  return status_;
}

void PhoneSession::start(const std::optional<LinkConfig>& config, std::function<void(const LinkConnected&)> on_connected,
                         const SessionOptions& options) {
  if (running_) {
    show_preview();
    return;
  }
  if (thread_.joinable()) thread_.join();
  audio_offset_ms_ = options.audio_offset_ms;
  running_ = true;
  stop_ = false;
  thread_id_ = 0;
  src_dirty_ = true;  // apply the latest source, also if it was set before this start
  thread_ = std::thread([this, config, on_connected = std::move(on_connected), options]() mutable {
    run(config, std::move(on_connected), options);
  });
}

void PhoneSession::show_preview() {
  if (HWND h = hwnd_.load()) PostMessageW(h, kMsgShow, 0, 0);
}

void PhoneSession::stop() {
  stop_ = true;
  // Wake the worker. It may not have its message queue yet, so try until the message is in.
  while (running_) {
    const DWORD id = thread_id_.load();
    if (id && PostThreadMessageW(id, WM_QUIT, 0, 0)) break;
    Sleep(5);
  }
  if (thread_.joinable()) thread_.join();
}

void PhoneSession::run(std::optional<LinkConfig> config, std::function<void(const LinkConnected&)> on_connected,
                       SessionOptions options) {
  {
    MSG first;
    PeekMessageW(&first, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // creates the message queue
    thread_id_ = GetCurrentThreadId();
  }
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const bool mf_ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));

  {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = PreviewProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPreviewClass;
    RegisterClassW(&wc);
    const std::wstring title = L"PhoneCam preview";
    HWND hwnd = CreateWindowExW(0, kPreviewClass, title.c_str(), WS_OVERLAPPEDWINDOW | (options.show_preview ? WS_VISIBLE : 0),
                                CW_USEDEFAULT, CW_USEDEFAULT, 1280, 760, nullptr, nullptr, inst,
                                nullptr);
    if (hwnd) {
      // Dark title bar (attribute 20, 19 on older Windows 10 builds).
      BOOL dark = TRUE;
      if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark)))) {
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
      }
    }
    if (hwnd) exclude_from_capture(hwnd);  // never film our own preview
    hwnd_ = hwnd;

    // Everything that lives on the graphics device. It can all be thrown away and rebuilt when the
    // device is lost (driver update, GPU reset or switch); the camera and the link stay up.
    ComPtr<ID3D11Device> device;
    std::unique_ptr<PreviewRenderer> renderer;
    std::unique_ptr<H264Decoder> decoder;
    std::unique_ptr<FrameConverter> converter;
    PhoneLink link;
    bool ready = false;
    std::wstring fatal;  // why not
    auto build_graphics = [&] {
      if (!hwnd || !mf_ok || !create_device(device)) {
        fatal = L"Could not start Direct3D 11 / Media Foundation.";
        return false;
      }
      renderer = std::make_unique<PreviewRenderer>();
      decoder = std::make_unique<H264Decoder>();
      converter = std::make_unique<FrameConverter>();
      if (!renderer->init(hwnd, device.Get())) {
        fatal = L"Could not start the preview on the graphics device.";
      } else if (!decoder->init(device.Get())) {
        fatal = decoder->error_text();
      } else if (!converter->init(device.Get(), options.out_width, options.out_height)) {
        fatal = L"virtual camera: could not set up the converter";
      } else {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(renderer.get()));
        fatal.clear();
        return true;
      }
      return false;
    };
    ready = build_graphics();

    // The virtual camera: shared memory read by the PhoneCam DirectShow filter.
    CameraOutput camera;
    std::wstring camera_problem;
    if (!camera.open(options.out_width, options.out_height, options.out_fps)) {
      camera_problem = std::wstring(L"virtual camera: ") + camera.error_text();
    }
    const std::int64_t out_interval_us = static_cast<std::int64_t>(1e6 / options.out_fps);
    const std::uint8_t* last_bgr = nullptr;  // last converted picture, valid until the next convert
    std::int64_t last_send_us = 0, last_frame_us = 0, last_consumer_check = 0;
    bool consumer = false;
    std::int64_t next_slot_us = 0;  // earliest time for the next new picture, so out_fps is not exceeded
    bool convert_pending = false;   // a picture newer than the last one handed to the converter is waiting

    // Microphone: phone audio -> jitter buffer (the lip-sync delay) -> WASAPI -> "CABLE Input".
    AudioJitterBuffer jitter;
    WasapiRender audio_out;
    AudioMixer mixer(jitter);
    WasapiLoopback loopback;
    MicConfig mic;
    std::wstring loopback_problem;
    std::int64_t last_loop_try = -10'000'000;
    std::int64_t last_audio_try = -10'000'000;
    std::wstring audio_problem = L"checking the virtual cable...";
    const bool link_on = config.has_value();
    bool link_up = false;  // the phone link is running (it is stopped while all streams are off)
    if (link_on) {
      link.set_audio_sink([&jitter](const std::int16_t* s, std::size_t n) { jitter.push(s, n); },
                          [&jitter] { jitter.reset(); });
      link.start(*config, on_connected);
      link_up = true;
    }

    DecodedFrame last;
    bool have_frame = false;
    // When each access unit arrived, by pts: the decoder may hand out an older picture than the one
    // just fed to it.
    std::array<std::pair<std::int64_t, std::int64_t>, 32> arrivals{};  // pts, receive time
    std::size_t next_arrival = 0;

    // Camera source: the phone, or the desktop (monitor, region, window).
    SourceSpec src;
    bool src_desktop = false, src_off = false;
    std::unique_ptr<DesktopCapture> dcap;
    std::unique_ptr<WindowCapture> wcap;
    std::wstring src_problem;
    bool fell_back = false;
    IRect src_screen{};
    std::int64_t last_grab = 0, last_window_check = 0;
    auto apply_source = [&](const SourceSpec& spec) {
      const bool was_desktop = src_desktop, was_off = src_off;
      dcap.reset();
      wcap.reset();
      src_problem.clear();
      src_screen = {};
      if (spec.generation != src.generation) fell_back = false;
      src = spec;
      src_desktop = spec.desktop();
      src_off = spec.off();
      if (converter) converter->set_fill(src_desktop && spec.fill);
      have_frame = false;
      convert_pending = false;
      if (converter) converter->discard();
      last = DecodedFrame{};
      last_grab = 0;
      if (src_desktop && ready) {
        if (spec.kind == SourceKind::Window) {
          wcap = std::make_unique<WindowCapture>();
          if (!wcap->open(device.Get(), spec.window, spec.cursor)) {
            src_problem = wcap->error();
            wcap.reset();
          }
        } else {
          const auto mons = list_monitors();
          if (spec.monitor < 0 || spec.monitor >= static_cast<int>(mons.size())) {
            src_problem = L"that monitor is not connected";
          } else if (mons[static_cast<std::size_t>(spec.monitor)].adapter != 0) {
            src_problem = L"that monitor is attached to another graphics card, which PhoneCam cannot capture yet";
          } else {
            dcap = std::make_unique<DesktopCapture>();
            const IRect region = spec.kind == SourceKind::Region ? spec.region : IRect{};
            if (dcap->open(device.Get(), mons[static_cast<std::size_t>(spec.monitor)].output, region, spec.cursor)) {
              src_screen = dcap->screen_rect();
            } else {
              src_problem = dcap->error();
              if (src_problem.empty()) src_problem = L"cannot capture the desktop";
              dcap.reset();
            }
          }
        }
      }
      if (src_off && link_up) {  // stop everything: the phone is disconnected and its sound stops
        link.request_stop();  // the link thread winds down on its own; the preview keeps running
        link_up = false;
        jitter.reset();
      } else if (!src_off && was_off && link_on && !link_up) {  // coming back: search for the phone again
        if (ready) decoder->flush();
        link.start(*config, on_connected);
        link_up = true;
      } else if (!src_desktop && was_desktop && link_up) {
        if (ready) decoder->flush();
        link.need_keyframe();  // the phone picture resumes at its next keyframe
      }
    };
    // Device lost: release everything on it. rebuild() follows from the loop.
    int rebuild_failures = 0;
    std::int64_t next_rebuild = 0;
    auto drop_graphics = [&] {
      if (hwnd) SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      dcap.reset();
      wcap.reset();
      last = DecodedFrame{};
      have_frame = false;
      convert_pending = false;
      last_bgr = nullptr;
      converter.reset();
      if (decoder) decoder->shutdown();
      decoder.reset();
      renderer.reset();
      if (device) {  // the window can take a new swap chain only once the old one is really gone
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(context.Put());
        context->ClearState();
        context->Flush();
      }
      device.Reset();
      ready = false;
    };
    RateMeter shown;
    WindowStat recv_screen, enc_screen;
    std::int64_t last_draw = 0, last_status = 0, last_target = 0;

    MSG msg;
    bool quit = hwnd == nullptr;
    while (!quit && !stop_) {
      HANDLE ev = link_up ? link.video_event() : nullptr;
      const DWORD r = MsgWaitForMultipleObjects(ev ? 1 : 0, ev ? &ev : nullptr, FALSE,
                                                // short while a picture is being converted, long when idle
                                                converter && converter->pending() ? 2 : (consumer || src_desktop) ? 10 : 100,
                                                QS_ALLINPUT);
      while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) quit = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }
      if (quit || stop_) break;

      if (ready && FAILED(device->GetDeviceRemovedReason())) {
        drop_graphics();
        fatal = L"The graphics device was lost.";
        next_rebuild = 0;
      }
      if (!ready && hwnd && steady_us() >= next_rebuild) {
        drop_graphics();  // whatever a failed attempt left behind
        ready = build_graphics();
        if (ready) {
          rebuild_failures = 0;
          apply_source(src);  // captures live on the new device
          if (link_up) link.need_keyframe();
        } else {
          ++rebuild_failures;
          next_rebuild = steady_us() + (rebuild_failures >= 3 ? 5'000'000 : 1'000'000);
        }
      }

      if (src_dirty_.exchange(false)) {
        SourceSpec wanted;
        {
          std::lock_guard<std::mutex> lk(src_mu_);
          wanted = pending_src_;
        }
        apply_source(wanted);
      }

      bool new_frame = false;
      if (link_up && r == WAIT_OBJECT_0) {
        AccessUnit au;
        while (link.pop_video(au)) {
          if (src_desktop || !ready) continue;  // the desktop is the camera, or no decoder right now
          arrivals[next_arrival++ % arrivals.size()] = {au.pts_us, au.recv_us};
          bool accepted = decoder->decode(au.data.data(), au.data.size(), au.pts_us);
          DecodedFrame f;
          auto drain = [&] {
            for (;;) {
              const auto res = decoder->get_output(f);
              if (res == H264Decoder::Result::Frame) {
                last = f;
                have_frame = true;
                new_frame = true;
                const std::int64_t now = steady_us();
                last_frame_us = now;
                for (const auto& [pts, received] : arrivals) {
                  if (pts == f.pts_us && received != 0) {
                    recv_screen.add(now, now - received);
                    break;
                  }
                }
                if (link.snapshot().clock_ready) {
                  enc_screen.add(now, now - link.to_pc_us(f.pts_us));
                }
              } else if (res == H264Decoder::Result::Error) {
                decoder->flush();
                link.need_keyframe();
                return;
              } else {
                return;
              }
            }
          };
          drain();
          if (!accepted) {  // decoder was full: it has drained now, retry once
            if (!decoder->decode(au.data.data(), au.data.size(), au.pts_us)) {
              decoder->flush();
              link.need_keyframe();
            }
            drain();
          }
        }
      }

      const std::int64_t now = steady_us();

      if (camera.is_open() && ready && now - last_consumer_check > 200'000) {
        last_consumer_check = now;
        consumer = camera.consumer_connected();
      }
      const bool visible = hwnd && IsWindowVisible(hwnd) && !IsIconic(hwnd);

      // Desktop source: take a picture at the desktop frame rate, only while someone looks at it.
      if (src_desktop) {
        if (src.kind == SourceKind::Window && now - last_window_check > 1'000'000) {
          last_window_check = now;
          if (!IsWindow(src.window)) {  // closed: go back to the phone and say why
            SourceSpec back;
            back.cursor = src.cursor;
            back.fill = src.fill;
            back.fps = src.fps;
            back.generation = src.generation;
            apply_source(back);
            src_problem = L"that window was closed, so the camera is back on the phone";
            fell_back = true;
          }
        }
        const std::int64_t interval = 1'000'000 / (src.fps >= 30 ? 30 : 15);
        if ((dcap || wcap) && (consumer || visible) && now - last_grab >= interval - 2000) {
          DecodedFrame df;
          const bool ok = dcap ? dcap->grab(df) : wcap->grab(df);
          if (ok) {
            last = df;
            have_frame = true;
            new_frame = true;
            last_frame_us = now;
            last_grab = now;
            src_problem.clear();
          } else if (dcap && !dcap->error().empty()) {
            src_problem = dcap->error();
          }
        }
      }

      if (now - last_status > 100'000) {  // status for the UI
        last_status = now;
        const LinkSnapshot snap = link_up ? link.snapshot() : LinkSnapshot{};
        const AudioJitterStats js = jitter.stats();
        std::lock_guard<std::mutex> lk(status_mu_);
        status_ = snap;
        graphics_problem_ = !ready && rebuild_failures >= 3 ? fatal : std::wstring();
        audio_.device_open = audio_out.running();
        audio_.problem = audio_problem;
        audio_.format_problem = format_problem(snap);
        audio_.fill_ms = js.fill_ms;
        audio_.target_ms = js.target_ms;
        audio_.underruns = js.underruns;
        audio_.drops = js.drops;
        mic_levels_.mix = mixer.levels();
        mic_levels_.loopback_open = loopback.running();
        mic_levels_.loopback_problem = loopback_problem;
        std::lock_guard<std::mutex> sk(src_mu_);
        src_status_ = SourceStatus{src.kind, src_problem, src_screen, src.generation, fell_back};
      }

      // Microphone mix settings, and PC sound capture (loopback) while the mode needs it.
      if (mic_dirty_.exchange(false)) {
        std::lock_guard<std::mutex> lk(mic_mu_);
        mic = mic_cfg_;
      }
      const bool pc_wanted = mic.mode != MicMode::Phone && !src_off;
      {
        MixerSettings ms;
        ms.mode = mic.mode;
        ms.phone_gain_pct = mic.phone_gain_pct;
        ms.pc_gain_pct = mic.pc_gain_pct;
        ms.mute = mic.mute || src_off;  // "stop all streams" silences the microphone too
        mixer.set(ms);
      }
      if (!pc_wanted) {
        if (loopback.running()) loopback.close();
        loopback_problem.clear();
      } else if ((!loopback.running() || loopback.failed() || loopback.endpoint_id() != mic.loopback_id) &&
                 now - last_loop_try > 1'500'000) {
        last_loop_try = now;
        loopback.close();
        mixer.reset_pc();
        if (mic.loopback_id.empty() && default_speaker_is_cable()) {  // it would feed the microphone back into itself
          loopback_problem = L"Windows' default speaker is the VB-CABLE; pick your real speakers under PC sound from";
        } else if (loopback.open(mic.loopback_id, [&mixer](const float* s, std::size_t n) { mixer.push_pc(s, n); })) {
          loopback_problem.clear();
        } else {
          loopback_problem = L"cannot capture the PC sound: " + loopback.error();
        }
      }

      // Microphone output: (re)open the virtual cable now and then, so installing or renaming it while
      // the app runs just works. Without VB-CABLE the audio is simply not played.
      if ((link_up || pc_wanted) && (!audio_out.running() || audio_out.failed()) && now - last_audio_try > 3'000'000) {
        last_audio_try = now;
        if (audio_out.failed()) audio_out.close();
        const MicSetupInfo mic_info = check_mic_setup();
        if (mic_info.result.state == MicSetup::CableMissing) {
          audio_problem = L"VB-CABLE is not installed";
        } else if (!audio_out.open(mic_info.render_id, [&mixer](std::int16_t* o, std::size_t n) { mixer.pull(o, n); })) {
          audio_problem = L"cannot open the virtual cable: " + audio_out.error();
        } else {
          audio_problem.clear();
        }
      }

      // Lip sync: hold the audio as long as the picture takes to reach the camera, plus the user's offset.
      if (link_up && now - last_target > 500'000) {
        last_target = now;
        jitter.set_target_ms(audio_target_ms(have_frame && !src_desktop ? recv_screen.average(now) / 1000.0 : 30.0, audio_offset_ms_));
      }

      // Virtual camera output: send a new picture as soon as it is decoded (at most out_fps),
      // and repeat the last one if the phone is late, so apps keep getting frames. After one
      // second without a picture we stop sending and the filter shows "no source".
      if (camera.is_open() && ready) {
        const bool phone_ok =
            have_frame && last_frame_us != 0 && now - last_frame_us < 1'000'000;
        if (new_frame) convert_pending = true;
        if (consumer && phone_ok) {
          // Always the newest picture, at most out_fps of them; a quarter frame of slack absorbs jitter.
          if (convert_pending && now >= next_slot_us - out_interval_us / 4) {
            if (converter->submit(last)) next_slot_us = std::max(next_slot_us, now - out_interval_us / 4) + out_interval_us;
            convert_pending = false;
          }
          if (const std::uint8_t* bgr = converter->collect()) {
            last_bgr = bgr;
            camera.send(bgr);
            last_send_us = now;
          } else if (!converter->pending() && !convert_pending && last_bgr &&
                     now - last_send_us >= out_interval_us * 3 / 2) {
            camera.send(last_bgr);
            last_send_us = now;
          }
        } else {
          converter->discard();
        }
      }

      if (ready && visible && (new_frame || now - last_draw > 200'000)) {
        last_draw = now;
        const LinkSnapshot snap = link_up ? link.snapshot() : LinkSnapshot{};
        std::wstring text;
        if (!camera_problem.empty() && !camera.is_open() && !src_desktop && !src_off) {
          text = L"PhoneCam preview\n" + camera_problem + L"\n";
        } else if (src_off) {
          text = L"PhoneCam preview   all streams are stopped: the camera shows \"no source\".\n";
        } else if (src_desktop) {
          const wchar_t* what = src.kind == SourceKind::Window ? L"a window"
                                : src.kind == SourceKind::Region ? L"a region of a monitor" : L"a monitor";
          text = std::wstring(L"PhoneCam preview   source: the desktop (") + what + L"), " +
                 std::to_wstring(src.fps >= 30 ? 30 : 15) + L" fps, " + (src.fill ? L"fill" : L"fit") + L"\n";
          if (!src_problem.empty()) text += L"problem: " + src_problem + L"\n";
          text += (!camera_problem.empty()
                       ? camera_problem
                       : L"virtual camera: " + std::to_wstring(options.out_width) + L"x" + std::to_wstring(options.out_height) +
                             (consumer ? L", an app is using it" : L", no app is using it")) + L"\n";
          text += audio_line(audio_out.running(), audio_problem, jitter.stats(), snap) + L"\n" +
                  meter_line(mic.mode, mic.mute, mixer.levels(), loopback_problem);
        } else {
          Overlay ov;
          text = ov.text(widen(snap.host), snap, decoder->hardware(), decoder->error_text(), shown.per_second(now),
                         recv_screen.average(now) / 1000.0, recv_screen.maximum(now) / 1000.0,
                         enc_screen.average(now) / 1000.0, enc_screen.maximum(now) / 1000.0,
                         have_frame,
                         !camera_problem.empty()
                             ? camera_problem
                             : L"virtual camera: " + std::to_wstring(options.out_width) + L"x" +
                                   std::to_wstring(options.out_height) + L" @" +
                                   std::to_wstring(static_cast<int>(options.out_fps)) +
                                   (consumer ? L", an app is using it" : L", no app is using it"),
                         audio_line(audio_out.running(), audio_problem, jitter.stats(), snap) + L"\n" +
                             meter_line(mic.mode, mic.mute, mixer.levels(), loopback_problem));
        }
        if (!renderer->present(have_frame && (src_desktop || snap.state == LinkState::Connected) ? &last : nullptr,
                               text) &&
            SUCCEEDED(device->GetDeviceRemovedReason())) {
          ShowWindow(hwnd, SW_HIDE);  // a preview failure only costs the preview; a lost device is rebuilt
        }
        if (new_frame) shown.add(steady_us());
      }
    }

    link.stop();
    {
      std::lock_guard<std::mutex> lk(status_mu_);
      status_ = LinkSnapshot{};
      graphics_problem_.clear();
    }
    camera.close();
    drop_graphics();
    hwnd_ = nullptr;
    if (hwnd && IsWindow(hwnd)) DestroyWindow(hwnd);
    loopback.close();
    audio_out.close();
  }
  if (mf_ok) MFShutdown();
  CoUninitialize();
  running_ = false;
}

}  // namespace phonecam
