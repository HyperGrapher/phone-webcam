// SPDX-License-Identifier: MIT
#include "phone_session.h"

#include <d3d11.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <objbase.h>

#include <iomanip>
#include <sstream>

#include "../platform/common/clock.h"
#include "../platform/audio/audio_devices.h"
#include "../platform/audio/wasapi_render.h"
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
constexpr UINT kMsgStop = WM_APP + 11;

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
    case kMsgStop:
      DestroyWindow(hwnd);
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

std::wstring audio_line(bool open, const std::wstring& problem, const AudioJitterStats& js,
                        const LinkSnapshot& link) {
  std::wostringstream o;
  o << std::fixed << std::setprecision(0);
  if (!open) {
    o << L"microphone: not playing (" << problem << L")";
  } else if (link.state != LinkState::Connected || link.audio_per_s < 1) {
    o << L"microphone: virtual cable open, waiting for audio";
  } else {
    o << L"microphone: playing, delay " << js.fill_ms << L" ms (target " << js.target_ms << L"), underruns "
      << js.underruns << L", trimmed " << js.drops;
  }
  return o.str();
}

const wchar_t* problem_text(LinkProblem p) {
  switch (p) {
    case LinkProblem::WrongKey: return L"the phone does not share this PC's key. Pair the phone again.";
    case LinkProblem::PhoneRefused: return L"the phone refused this PC. It may be paired with another PC. Pair again.";
    case LinkProblem::OtherPhone: return L"another phone answered; this PC is paired with a different phone.";
    case LinkProblem::ProtocolError: return L"the connection was broken by invalid data.";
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
    if (link.caps) {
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

LinkSnapshot PhoneSession::status() {
  std::lock_guard<std::mutex> lk(status_mu_);
  return status_;
}

void PhoneSession::start(const LinkConfig& config, std::function<void(const LinkConnected&)> on_connected,
                         const SessionOptions& options) {
  if (running_) {
    show_preview();
    return;
  }
  if (thread_.joinable()) thread_.join();
  audio_offset_ms_ = options.audio_offset_ms;
  running_ = true;
  thread_ = std::thread([this, config, on_connected = std::move(on_connected), options]() mutable {
    run(config, std::move(on_connected), options);
  });
}

void PhoneSession::show_preview() {
  if (HWND h = hwnd_.load()) PostMessageW(h, kMsgShow, 0, 0);
}

void PhoneSession::stop() {
  if (HWND h = hwnd_.load()) PostMessageW(h, kMsgStop, 0, 0);
  if (thread_.joinable()) thread_.join();
}

void PhoneSession::run(LinkConfig config, std::function<void(const LinkConnected&)> on_connected,
                       SessionOptions options) {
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
    hwnd_ = hwnd;

    ComPtr<ID3D11Device> device;
    PreviewRenderer renderer;
    H264Decoder decoder;
    PhoneLink link;
    bool ready = hwnd && mf_ok && create_device(device) && renderer.init(hwnd, device.Get());
    const wchar_t* fatal = nullptr;
    if (!ready) {
      fatal = L"Could not start Direct3D 11 / Media Foundation.";
    } else if (!decoder.init(device.Get())) {
      fatal = decoder.error_text();
      ready = false;
    }
    if (hwnd) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&renderer));

    // The virtual camera: shared memory read by the PhoneCam DirectShow filter.
    FrameConverter converter;
    CameraOutput camera;
    std::wstring camera_problem;
    if (ready) {
      if (!converter.init(device.Get(), options.out_width, options.out_height)) {
        camera_problem = L"virtual camera: could not set up the converter";
      } else if (!camera.open(options.out_width, options.out_height, options.out_fps)) {
        camera_problem = L"virtual camera: could not create the shared memory (is another PhoneCam running?)";
      }
    }
    const std::int64_t out_interval_us = static_cast<std::int64_t>(1e6 / options.out_fps);
    const std::uint8_t* last_bgr = nullptr;  // last converted picture, valid until the next convert
    std::int64_t last_send_us = 0, last_frame_us = 0, last_consumer_check = 0;
    bool consumer = false;

    // Microphone: phone audio -> jitter buffer (the lip-sync delay) -> WASAPI -> "CABLE Input".
    AudioJitterBuffer jitter;
    WasapiRender audio_out;
    std::int64_t last_audio_try = -10'000'000;
    std::wstring audio_problem = L"checking the virtual cable...";
    if (ready) {
      link.set_audio_sink([&jitter](const std::int16_t* s, std::size_t n) { jitter.push(s, n); },
                          [&jitter] { jitter.reset(); });
      link.start(config, std::move(on_connected));
    }

    DecodedFrame last;
    bool have_frame = false;
    RateMeter shown;
    WindowStat recv_screen, enc_screen;
    std::int64_t last_draw = 0, last_status = 0, last_target = 0;

    MSG msg;
    bool quit = hwnd == nullptr;
    while (!quit) {
      HANDLE ev = ready ? link.video_event() : nullptr;
      const DWORD r = MsgWaitForMultipleObjects(ev ? 1 : 0, ev ? &ev : nullptr, FALSE,
                                                camera.is_open() ? 15 : 100, QS_ALLINPUT);
      while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) quit = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }
      if (quit) break;

      bool new_frame = false;
      if (ready && r == WAIT_OBJECT_0) {
        AccessUnit au;
        while (link.pop_video(au)) {
          bool accepted = decoder.decode(au.data.data(), au.data.size(), au.pts_us);
          DecodedFrame f;
          auto drain = [&] {
            for (;;) {
              const auto res = decoder.get_output(f);
              if (res == H264Decoder::Result::Frame) {
                last = f;
                have_frame = true;
                new_frame = true;
                const std::int64_t now = steady_us();
                last_frame_us = now;
                recv_screen.add(now, now - au.recv_us);
                if (link.snapshot().clock_ready) {
                  enc_screen.add(now, now - link.to_pc_us(au.pts_us));
                }
              } else if (res == H264Decoder::Result::Error) {
                decoder.flush();
                link.need_keyframe();
                return;
              } else {
                return;
              }
            }
          };
          drain();
          if (!accepted) {  // decoder was full: it has drained now, retry once
            if (!decoder.decode(au.data.data(), au.data.size(), au.pts_us)) {
              decoder.flush();
              link.need_keyframe();
            }
            drain();
          }
        }
      }

      const std::int64_t now = steady_us();

      if (ready && now - last_status > 100'000) {
        last_status = now;
        const LinkSnapshot snap = link.snapshot();
        const AudioJitterStats js = jitter.stats();
        std::lock_guard<std::mutex> lk(status_mu_);
        status_ = snap;
        audio_.device_open = audio_out.running();
        audio_.problem = audio_problem;
        audio_.fill_ms = js.fill_ms;
        audio_.target_ms = js.target_ms;
        audio_.underruns = js.underruns;
        audio_.drops = js.drops;
      }

      // Microphone output: (re)open the virtual cable now and then, so installing or renaming it while
      // the app runs just works. Without VB-CABLE the audio is simply not played.
      if (ready && (!audio_out.running() || audio_out.failed()) && now - last_audio_try > 3'000'000) {
        last_audio_try = now;
        if (audio_out.failed()) audio_out.close();
        const MicSetupInfo mic = check_mic_setup();
        if (mic.result.state == MicSetup::CableMissing) {
          audio_problem = L"VB-CABLE is not installed";
        } else if (!audio_out.open(mic.render_id, &jitter)) {
          audio_problem = L"cannot open the virtual cable: " + audio_out.error();
        } else {
          audio_problem.clear();
        }
      }

      // Lip sync: hold the audio as long as the picture takes to reach the camera, plus the user's offset.
      if (ready && now - last_target > 500'000) {
        last_target = now;
        jitter.set_target_ms(audio_target_ms(have_frame ? recv_screen.average(now) / 1000.0 : 30.0, audio_offset_ms_));
      }

      // Virtual camera output: send a new picture as soon as it is decoded (at most out_fps),
      // and repeat the last one if the phone is late, so apps keep getting frames. After one
      // second without a picture we stop sending and the filter shows "no source".
      if (camera.is_open() && ready) {
        if (now - last_consumer_check > 200'000) {
          last_consumer_check = now;
          consumer = camera.consumer_connected();
        }
        const bool phone_ok =
            have_frame && last_frame_us != 0 && now - last_frame_us < 1'000'000;
        if (consumer && phone_ok) {
          if (new_frame && now - last_send_us >= out_interval_us / 2) {
            if (const std::uint8_t* bgr = converter.convert(last)) {
              last_bgr = bgr;
              camera.send(bgr);
              last_send_us = now;
            }
          } else if (!new_frame && last_bgr && now - last_send_us >= out_interval_us * 3 / 2) {
            camera.send(last_bgr);
            last_send_us = now;
          }
        }
      }

      const bool visible = hwnd && IsWindowVisible(hwnd) && !IsIconic(hwnd);
      if (visible && (new_frame || now - last_draw > 200'000)) {
        last_draw = now;
        const LinkSnapshot snap = ready ? link.snapshot() : LinkSnapshot{};
        std::wstring text;
        if (fatal) {
          text = std::wstring(L"PhoneCam debug preview\n") + fatal;
        } else {
          Overlay ov;
          text = ov.text(widen(snap.host), snap, decoder.hardware(), decoder.error_text(), shown.per_second(now),
                         recv_screen.average(now) / 1000.0, recv_screen.maximum(now) / 1000.0,
                         enc_screen.average(now) / 1000.0, enc_screen.maximum(now) / 1000.0,
                         have_frame,
                         !camera_problem.empty()
                             ? camera_problem
                             : L"virtual camera: " + std::to_wstring(options.out_width) + L"x" +
                                   std::to_wstring(options.out_height) + L" @" +
                                   std::to_wstring(static_cast<int>(options.out_fps)) +
                                   (consumer ? L", an app is using it" : L", no app is using it"),
                         audio_line(audio_out.running(), audio_problem, jitter.stats(), snap));
        }
        if (!renderer.present(have_frame && snap.state == LinkState::Connected ? &last : nullptr,
                              text)) {
          break;  // device lost: close the window; the user can reopen it
        }
        if (new_frame) shown.add(steady_us());
      }
    }

    link.stop();
    {
      std::lock_guard<std::mutex> lk(status_mu_);
      status_ = LinkSnapshot{};
    }
    camera.close();
    last = DecodedFrame{};
    decoder.shutdown();
    if (hwnd) {
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      if (IsWindow(hwnd)) DestroyWindow(hwnd);
    }
    hwnd_ = nullptr;
    audio_out.close();
  }
  if (mf_ok) MFShutdown();
  CoUninitialize();
  running_ = false;
}

}  // namespace phonecam
