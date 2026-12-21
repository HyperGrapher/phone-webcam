// SPDX-License-Identifier: MIT
#pragma once
// Finds the paired phone (last address, then UDP discovery), runs the encrypted handshake, keeps
// reconnecting, and hands decoded-ready access units to the render thread. All socket I/O happens
// on the link's own thread.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "phonecam/core/au_queue.h"
#include "phonecam/core/caps.h"
#include "phonecam/core/clock_sync.h"
#include "phonecam/core/frame.h"
#include "phonecam/core/handshake.h"
#include "phonecam/core/stats.h"

namespace phonecam {

enum class LinkState { Searching, Connecting, Connected };

/// Why the last attempt failed, for the user. Cleared by a successful connection.
enum class LinkProblem {
  None,
  WrongKey,         // the phone answered but does not share our key: pair again
  PhoneRefused,     // the phone closed the connection during the handshake (paired with another PC?)
  OtherPhone,       // a phone with a different id answered; this PC is paired with another phone
  ProtocolError,    // garbage or failed authentication after the handshake
  SendStalled,      // the phone stopped reading what we send
  Internal,         // the link thread hit an error (crypto, memory)
};

struct LinkConfig {
  PairKey key{};
  Id pc_id{};
  std::optional<Id> phone_id;  // paired phone, once learned
  std::string manual_host;     // non-empty: connect only here, no discovery
  std::string last_host;       // tried first
  std::uint16_t port = 47110;
};

/// Reported (on the link thread) after each successful handshake.
struct LinkConnected {
  std::string host;
  std::uint16_t port = 0;
  Id phone_id{};
  std::string phone_name;  // from discovery, may be empty
};

struct LinkSnapshot {
  LinkState state = LinkState::Searching;
  LinkProblem problem = LinkProblem::None;
  std::string host;  // address in use or last tried
  std::optional<PhoneCaps> caps;
  bool clock_ready = false;
  std::int64_t clock_offset_us = 0;  // phone minus PC
  std::int64_t rtt_us = 0;
  double video_fps = 0;
  double video_mbps = 0;
  double audio_per_s = 0;
  std::uint64_t dropped_au = 0;
  std::uint64_t connects = 0;
};

class PhoneLink {
 public:
  PhoneLink() = default;
  ~PhoneLink() { stop(); }

  void start(const LinkConfig& config, std::function<void(const LinkConnected&)> on_connected = {});
  void stop();
  /// Tells the link thread to end without waiting for it. start() or stop() joins it later.
  void request_stop() { stop_ = true; }

  /// Phone audio (mono s16 at 48 kHz) as it arrives; `reset` runs when a new connection starts.
  /// Both run on the link thread. Set before start().
  using AudioSink = std::function<void(const std::int16_t* samples, std::size_t count)>;
  void set_audio_sink(AudioSink sink, std::function<void()> reset) {
    audio_sink_ = std::move(sink);
    audio_reset_ = std::move(reset);
  }

  /// Signalled when an access unit is queued.
  HANDLE video_event() const { return event_; }
  bool pop_video(AccessUnit& out);
  /// The decoder failed or fell behind: flush and ask the phone for a keyframe.
  void need_keyframe();

  LinkSnapshot snapshot();
  std::int64_t to_pc_us(std::int64_t phone_us);

 private:
  void run();
  void run_attempts();
  /// One connection, from TCP connect to the end. Returns true if the handshake succeeded.
  bool run_connection(const std::string& host, std::uint16_t port, const std::string& phone_name);
  void handle_frame(Frame& f, std::int64_t now_us, bool& want_keyframe);
  void set_state(LinkState s, const std::string& host = {});
  void set_problem(LinkProblem p);
  bool sleep_ms(int ms);  // false when stopping

  LinkConfig config_;
  std::function<void(const LinkConnected&)> on_connected_;
  AudioSink audio_sink_;
  std::function<void()> audio_reset_;
  std::vector<std::int16_t> pcm_;  // link thread: the audio block being handed on
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> keyframe_requested_{false};
  HANDLE event_ = nullptr;

  std::mutex mu_;  // guards everything below
  AuQueue queue_{4};
  ClockSync clock_;
  LinkState state_ = LinkState::Searching;
  LinkProblem problem_ = LinkProblem::None;
  std::string host_in_use_;
  std::optional<PhoneCaps> caps_;
  RateMeter video_rate_;
  RateMeter audio_rate_;
  std::uint64_t connects_ = 0;
};

}  // namespace phonecam
