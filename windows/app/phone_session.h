// SPDX-License-Identifier: MIT
#pragma once
// One phone session (M3, M4): connects to the phone, decodes H.264, feeds the PhoneCam virtual
// camera and optionally shows a preview window with a stats overlay. Everything D3D11 lives on
// one worker thread that also owns the preview window.
#include <windows.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include <optional>

#include "../platform/link/phone_link.h"
#include "phonecam/core/audio_mixer.h"
#include "source_spec.h"

namespace phonecam {

struct SessionOptions {
  int out_width = 1280;    // virtual camera size (multiple of 4)
  int out_height = 720;
  float out_fps = 30.0f;
  bool show_preview = true;
  int audio_offset_ms = 0;  // initial lip-sync correction
};

class PhoneSession {
 public:
  ~PhoneSession() { stop(); }
  /// Starts a session. If one is already running, just shows its preview window.
  /// on_connected runs on the link thread after each successful handshake.
  /// Without a link config (not paired) the session still runs: the desktop can be the camera source.
  void start(const std::optional<LinkConfig>& config, std::function<void(const LinkConnected&)> on_connected,
             const SessionOptions& options);
  /// Shows (or brings forward) the preview window of the running session.
  void show_preview();
  void stop();
  bool running() const { return running_; }

  /// Latest link state, refreshed about ten times a second. Safe from any thread.
  LinkSnapshot status();

  /// What the microphone path is doing.
  struct AudioStatus {
    std::wstring format_problem;  // the phone sends audio that cannot be played, else empty
    bool device_open = false;  // writing into the virtual cable
    std::wstring problem;      // why not, when it is not open
    double fill_ms = 0;
    int target_ms = 0;
    std::uint64_t underruns = 0;
    std::uint64_t drops = 0;
  };
  AudioStatus audio_status();

  /// Switches the camera source. Takes effect within a few milliseconds; safe from any thread.
  /// Returns the request's generation: a SourceStatus with the same number answers it.
  std::uint64_t set_source(const SourceSpec& spec);
  /// Why the graphics side is not working (after repeated failed restarts), else empty.
  std::wstring graphics_problem();
  SourceStatus source_status();

  /// Microphone mode, volumes, mute and the output device to capture for "PC sound". Live; any thread.
  struct MicConfig {
    MicMode mode = MicMode::Phone;
    int phone_gain_pct = 100;
    int pc_gain_pct = 100;
    bool mute = false;
    std::wstring loopback_id;  // empty = Windows default playback device
  };
  void set_mic(const MicConfig& c);
  struct MicLevels {
    MixerLevels mix;
    bool loopback_open = false;
    std::wstring loopback_problem;  // why PC sound is not captured, when it should be
  };
  MicLevels mic_levels();

  /// Lip-sync correction in milliseconds (-200..200); positive delays the sound. Live.
  void set_audio_offset(int ms) { audio_offset_ms_ = ms; }

 private:
  void run(std::optional<LinkConfig> config, std::function<void(const LinkConnected&)> on_connected, SessionOptions options);

  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<bool> stop_{false};
  std::atomic<DWORD> thread_id_{0};  // set once the worker has a message queue
  std::uint64_t generation_ = 0;     // guarded by src_mu_
  std::wstring graphics_problem_;    // guarded by status_mu_
  std::atomic<HWND> hwnd_{nullptr};
  std::mutex status_mu_;
  LinkSnapshot status_;
  AudioStatus audio_;
  std::mutex src_mu_;
  SourceSpec pending_src_;
  std::atomic<bool> src_dirty_{false};
  SourceStatus src_status_;
  std::atomic<int> audio_offset_ms_{0};
  std::mutex mic_mu_;
  MicConfig mic_cfg_;
  std::atomic<bool> mic_dirty_{true};
  MicLevels mic_levels_;
};

}  // namespace phonecam
