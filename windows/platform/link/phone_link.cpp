// SPDX-License-Identifier: MIT
#include "phone_link.h"

#include <cstring>
#include <vector>

#include "../common/clock.h"
#include "../net/tcp_socket.h"
#include "phonecam/core/frame.h"
#include "phonecam/core/plain_frame.h"

namespace phonecam {

void PhoneLink::start(const std::string& host, std::uint16_t port) {
  stop();
  host_ = host;
  port_ = port;
  stop_ = false;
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

void PhoneLink::handle_frame(const Frame& f, std::int64_t now, bool& want_keyframe) {
  switch (f.type) {
    case FrameType::Video: {
      AccessUnit au;
      au.data = f.body;
      au.pts_us = f.pts_us;
      au.recv_us = now;
      au.keyframe = (f.flags & kFlagKeyframe) != 0;
      std::lock_guard<std::mutex> lk(mu_);
      video_rate_.add(now, static_cast<std::uint32_t>(f.body.size()));
      if (queue_.push(std::move(au))) want_keyframe = true;
      SetEvent(event_);
      break;
    }
    case FrameType::Audio: {
      std::lock_guard<std::mutex> lk(mu_);
      audio_rate_.add(now);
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

void PhoneLink::run() {
  std::vector<std::uint8_t> buf(64 * 1024);
  while (!stop_) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      state_ = LinkState::Connecting;
    }
    TcpSocket sock;
    if (!sock.connect(host_, port_, 2000)) {
      for (int i = 0; i < 10 && !stop_; ++i) Sleep(100);
      continue;
    }
    {
      std::lock_guard<std::mutex> lk(mu_);
      state_ = LinkState::Connected;
      ++connects_;
      clock_ = ClockSync();
      queue_ = AuQueue(4);
      video_rate_ = RateMeter();
      audio_rate_ = RateMeter();
    }
    PlainFrameReader reader;
    PlainFrameWriter writer;
    auto send_ctrl = [&](const std::string& json) {
      const auto bytes = ByteSpan(reinterpret_cast<const std::uint8_t*>(json.data()), json.size());
      auto wire = writer.seal(FrameType::Control, 0, steady_us(), bytes);
      return wire && sock.send_all(wire->data(), wire->size());
    };
    bool ok = send_ctrl(make_control("keyframe"));
    std::int64_t last_ping = 0;
    while (ok && !stop_) {
      std::int64_t now = steady_us();
      if (now - last_ping >= 1'000'000) {
        last_ping = now;
        auto wire = writer.seal(FrameType::Ping, 0, now, {});
        ok = wire && sock.send_all(wire->data(), wire->size());
        if (!ok) break;
      }
      if (keyframe_requested_.exchange(false)) ok = send_ctrl(make_control("keyframe"));
      const int n = sock.recv_some(buf.data(), buf.size(), 50);
      if (n < 0) break;
      if (n == 0) continue;
      now = steady_us();
      reader.push(ByteSpan(buf.data(), static_cast<std::size_t>(n)));
      Frame f;
      bool want_keyframe = false;
      PlainFrameReader::Status st;
      while ((st = reader.next(f)) == PlainFrameReader::Status::Frame) {
        handle_frame(f, now, want_keyframe);
      }
      if (st == PlainFrameReader::Status::Error) break;
      if (want_keyframe) ok = send_ctrl(make_control("keyframe"));
    }
    // Be polite: tell the phone we are leaving (ignored if the socket is already dead).
    send_ctrl(R"({"t":"bye"})");
    sock.close();
    for (int i = 0; i < 5 && !stop_; ++i) Sleep(100);
  }
}

}  // namespace phonecam
