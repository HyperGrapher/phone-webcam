// SPDX-License-Identifier: MIT
#include "phonecam/core/pc_channel.h"

namespace phonecam {

PcChannel::PcChannel(const ICrypto& crypto, const PairKey& key, const Id& pc_id, const Nonce& nonce,
                     std::optional<Id> expected_phone)
    : crypto_(crypto), hs_(crypto, key, pc_id, nonce), expected_phone_(expected_phone) {}

void PcChannel::push(ByteSpan data) {
  if (error_ != ChannelError::None) return;
  if (established_) {
    reader_->push(data);
    return;
  }
  pending_.insert(pending_.end(), data.begin(), data.end());
  if (pending_.size() < kHelloAckSize) return;

  Bytes auth;
  const auto e = hs_.on_hello_ack(ByteSpan(pending_.data(), kHelloAckSize), auth);
  if (e == HandshakeError::BadMac) {
    error_ = ChannelError::WrongKey;
    return;
  }
  if (e != HandshakeError::None) {
    error_ = ChannelError::BadHandshake;
    return;
  }
  if (expected_phone_ && !constant_time_equal(*expected_phone_, hs_.phone_id())) {
    error_ = ChannelError::UnexpectedPhone;
    return;
  }
  output_ = std::move(auth);
  reader_.emplace(crypto_, hs_.keys().recv(Role::Pc));
  writer_.emplace(crypto_, hs_.keys().send(Role::Pc));
  established_ = true;
  if (pending_.size() > kHelloAckSize) {  // frames may already follow the HELLO_ACK
    reader_->push(ByteSpan(pending_.data() + kHelloAckSize, pending_.size() - kHelloAckSize));
  }
  pending_.clear();
}

PcChannel::Status PcChannel::next(Frame& out) {
  if (error_ != ChannelError::None) return Status::Error;
  if (!established_) return Status::NeedMore;
  switch (reader_->next(out)) {
    case FrameReader::Status::Frame: return Status::Frame;
    case FrameReader::Status::Error:
      error_ = ChannelError::BadFrame;
      return Status::Error;
    case FrameReader::Status::NeedMore: break;
  }
  return Status::NeedMore;
}

Bytes PcChannel::take_output() {
  Bytes out;
  out.swap(output_);
  return out;
}

std::optional<Bytes> PcChannel::seal(FrameType type, std::uint8_t flags, std::int64_t pts_us,
                                     ByteSpan body) {
  if (!established_) return std::nullopt;
  return writer_->seal(type, flags, pts_us, body);
}

}  // namespace phonecam
