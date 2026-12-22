// SPDX-License-Identifier: MIT
#include "phone_link.h"

#include <cstring>
#include <exception>
#include <vector>

#include "../common/clock.h"
#include "../crypto/bcrypt_crypto.h"
#include "../net/tcp_socket.h"
#include "../net/udp_discovery.h"
#include "../security/secure_store.h"
#include "phonecam/core/pairing.h"
#include "phonecam/core/pc_channel.h"

namespace phonecam {
namespace {
constexpr std::int64_t kSilenceLimitUs = 5'000'000;     // read nothing for this long: link is dead
constexpr std::int64_t kHandshakeLimitUs = 3'000'000;
constexpr int kLastHostTimeoutMs = 800;
constexpr int kDiscoveryWaitMs = 500;
}  // namespace

void PhoneLink::start(const LinkConfig& config, std::function<void(const LinkConnected&)> on_connected) {
  stop();
  config_ = config;
  on_connected_ = std::move(on_connected);
  stop_ = false;
  {
    std::lock_guard<std::mutex> lk(mu_);
    state_ = LinkState::Searching;
    problem_ = LinkProblem::None;
    host_in_use_ = config.manual_host.empty() ? config.last_host : config.manual_host;
  }
  if (!event_) event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  thread_ = std::thread([this] { run(); });
}

void PhoneLink::stop() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  if (event_) {
    CloseHandle(event_);
    event_ = nullptr;
  }
}

bool PhoneLink::pop_video(AccessUnit& out) {
  std::lock_guard<std::mutex> lk(mu_);
  return queue_.pop(out);
}

void PhoneLink::need_keyframe() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.require_keyframe();
  }
  keyframe_requested_ = true;
}

std::int64_t PhoneLink::to_pc_us(std::int64_t phone_us) {
  std::lock_guard<std::mutex> lk(mu_);
  return clock_.to_pc_us(phone_us);
}

LinkSnapshot PhoneLink::snapshot() {
  const std::int64_t now = steady_us();
  std::lock_guard<std::mutex> lk(mu_);
  LinkSnapshot s;
  s.state = state_;
  s.problem = problem_;
  s.host = host_in_use_;
  s.caps = caps_;
  s.clock_ready = clock_.ready();
  s.clock_offset_us = clock_.offset_us();
  s.rtt_us = clock_.rtt_us();
  s.video_fps = video_rate_.per_second(now);
  s.video_mbps = video_rate_.bits_per_second(now) / 1e6;
  s.audio_per_s = audio_rate_.per_second(now);
  s.dropped_au = queue_.dropped();
  s.connects = connects_;
  return s;
}

void PhoneLink::set_state(LinkState s, const std::string& host) {
  std::lock_guard<std::mutex> lk(mu_);
  state_ = s;
  if (!host.empty()) host_in_use_ = host;
  if (s != LinkState::Connected) caps_.reset();
}

void PhoneLink::set_problem(LinkProblem p) {
  std::lock_guard<std::mutex> lk(mu_);
  problem_ = p;
}

bool PhoneLink::sleep_ms(int ms) {
  for (int i = 0; i < ms / 50 && !stop_; ++i) Sleep(50);
  return !stop_;
}

void PhoneLink::handle_frame(Frame& f, std::int64_t now, bool& want_keyframe) {
  switch (f.type) {
    case FrameType::Video: {
      AccessUnit au;
      const auto size = static_cast<std::uint32_t>(f.body.size());
      au.data = std::move(f.body);
      au.pts_us = f.pts_us;
      au.recv_us = now;
      au.keyframe = (f.flags & kFlagKeyframe) != 0;
      std::lock_guard<std::mutex> lk(mu_);
      video_rate_.add(now, size);
      if (queue_.push(std::move(au))) want_keyframe = true;
      SetEvent(event_);
      break;
    }
    case FrameType::Audio: {
      bool playable = true;
      {
        std::lock_guard<std::mutex> lk(mu_);
        audio_rate_.add(now);
        playable = !caps_ || audio_format_supported(*caps_);  // anything else would play as noise
      }
      if (playable && audio_sink_ && f.body.size() >= 2) {
        // s16 little-endian on the wire, and Windows runs on little-endian CPUs.
        pcm_.resize(f.body.size() / 2);
        std::memcpy(pcm_.data(), f.body.data(), pcm_.size() * 2);
        audio_sink_(pcm_.data(), pcm_.size());
      }
      break;
    }
    case FrameType::Control: {
      const std::string text(f.body.begin(), f.body.end());
      if (auto c = parse_caps(text)) {
        std::lock_guard<std::mutex> lk(mu_);
        caps_ = *c;
      }
      break;
    }
    case FrameType::Pong:
      if (f.body.size() >= 8) {
        std::uint64_t phone = 0;
        for (int i = 7; i >= 0; --i) phone = (phone << 8) | f.body[static_cast<std::size_t>(i)];
        std::lock_guard<std::mutex> lk(mu_);
        clock_.add_sample(f.pts_us, now, static_cast<std::int64_t>(phone));
      }
      break;
    case FrameType::Ping:
      break;
  }
}

bool PhoneLink::run_connection(const std::string& host, std::uint16_t port, const std::string& phone_name) {
  set_state(LinkState::Connecting, host);
  TcpSocket sock;
  if (!sock.connect(host, port, kLastHostTimeoutMs)) return false;

  static const std::unique_ptr<ICrypto> crypto = make_bcrypt_crypto();
  Nonce nonce{};
  if (!random_bytes(nonce.data(), nonce.size())) return false;
  PcChannel channel(*crypto, config_.key, config_.pc_id, nonce, config_.phone_id);

  const Bytes hello = channel.hello();
  if (!sock.send_all(hello.data(), hello.size())) return false;

  std::vector<std::uint8_t> buf(64 * 1024);
  const std::int64_t started = steady_us();
  while (!channel.established() && channel.error() == ChannelError::None) {
    if (stop_ || steady_us() - started > kHandshakeLimitUs) return false;
    const int n = sock.recv_some(buf.data(), buf.size(), 50);
    if (n < 0) {  // closed before answering: the phone does not accept this PC
      set_problem(LinkProblem::PhoneRefused);
      return false;
    }
    if (n > 0) channel.push(ByteSpan(buf.data(), static_cast<std::size_t>(n)));
  }
  switch (channel.error()) {
    case ChannelError::None: break;
    case ChannelError::WrongKey: set_problem(LinkProblem::WrongKey); return false;
    case ChannelError::UnexpectedPhone: set_problem(LinkProblem::OtherPhone); return false;
    default: set_problem(LinkProblem::ProtocolError); return false;
  }
  const Bytes auth = channel.take_output();
  if (!sock.send_all(auth.data(), auth.size())) return false;

  {
    std::lock_guard<std::mutex> lk(mu_);
    state_ = LinkState::Connected;
    problem_ = LinkProblem::None;
    ++connects_;
    clock_ = ClockSync();
    queue_ = AuQueue(4);
    video_rate_ = RateMeter();
    audio_rate_ = RateMeter();
  }
  if (audio_reset_) audio_reset_();
  if (on_connected_) on_connected_(LinkConnected{host, port, channel.phone_id(), phone_name});

  auto send = [&](FrameType t, std::int64_t pts, ByteSpan body) {
    const auto wire = channel.seal(t, 0, pts, body);
    return wire && sock.send_all(wire->data(), wire->size());
  };
  auto send_ctrl = [&](const std::string& json) {
    return send(FrameType::Control, steady_us(), ByteSpan(reinterpret_cast<const std::uint8_t*>(json.data()), json.size()));
  };

  bool ok = send_ctrl(make_control("keyframe"));
  std::int64_t last_ping = 0;
  std::int64_t last_rx = steady_us();
  while (ok && !stop_) {
    std::int64_t now = steady_us();
    if (now - last_rx > kSilenceLimitUs) break;  // phone went quiet (Wi-Fi drop, app killed)
    if (now - last_ping >= 1'000'000) {
      last_ping = now;
      ok = send(FrameType::Ping, now, {});
      if (!ok) break;
    }
    if (keyframe_requested_.exchange(false)) ok = send_ctrl(make_control("keyframe"));
    const int n = sock.recv_some(buf.data(), buf.size(), 50);
    if (n < 0) break;
    if (n == 0) continue;
    now = steady_us();
    last_rx = now;
    channel.push(ByteSpan(buf.data(), static_cast<std::size_t>(n)));
    Frame f;
    bool want_keyframe = false;
    PcChannel::Status st;
    while ((st = channel.next(f)) == PcChannel::Status::Frame) handle_frame(f, now, want_keyframe);
    if (st == PcChannel::Status::Error) {
      set_problem(LinkProblem::ProtocolError);
      break;
    }
    if (want_keyframe) ok = send_ctrl(make_control("keyframe"));
  }
  if (sock.send_timed_out()) {
    set_problem(LinkProblem::SendStalled);
  } else {
    // Be polite: tell the phone we are leaving (ignored if the socket is already dead).
    send_ctrl(R"({"t":"bye"})");
  }
  sock.close();
  return true;
}

void PhoneLink::run() {
  // Nothing thrown here (crypto, memory) may end the program: report it and try again.
  while (!stop_) {
    try {
      run_attempts();
    } catch (const std::exception&) {
      set_state(LinkState::Searching);
      set_problem(LinkProblem::Internal);
      sleep_ms(1000);
    }
  }
}

void PhoneLink::run_attempts() {
  const bool manual = !config_.manual_host.empty();
  std::string last_host = config_.last_host;
  while (!stop_) {
    set_state(LinkState::Searching);
    const std::int64_t cycle_start = steady_us();
    bool connected = false;

    if (manual) {
      connected = run_connection(config_.manual_host, config_.port, {});
    } else {
      // 1. The address that worked last time.
      if (!last_host.empty()) connected = run_connection(last_host, config_.port, {});
      // 2. Ask the network. A reply only tells us where to knock; the handshake decides.
      if (!connected && !stop_) {
        set_state(LinkState::Searching);
        if (auto hit = discover_phone(config_.pc_id, config_.phone_id, kDiscoveryWaitMs)) {
          connected = run_connection(hit->host, hit->reply.port, hit->reply.name);
          if (connected) last_host = hit->host;
        }
      }
    }
    if (stop_) break;

    // About one attempt per second. After a long session that just ended we retry at once.
    const std::int64_t spent_ms = (steady_us() - cycle_start) / 1000;
    if (spent_ms < 1000 && !sleep_ms(static_cast<int>(1000 - spent_ms))) break;
  }
}

}  // namespace phonecam
