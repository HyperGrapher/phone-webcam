// SPDX-License-Identifier: MIT
#include "phonecam/core/frame.h"

#include <cstring>

namespace phonecam {
namespace {

void put_u32(Bytes& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_u64(Bytes& b, std::uint64_t v) {
  for (int i = 0; i < 8; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
std::uint32_t get_u32(const std::uint8_t* p) {
  std::uint32_t v = 0;
  for (int i = 3; i >= 0; --i) v = (v << 8) | p[i];
  return v;
}
std::uint64_t get_u64(const std::uint8_t* p) {
  std::uint64_t v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
  return v;
}

std::array<std::uint8_t, kGcmNonceSize> make_nonce(const DirectionKeys& k, std::uint64_t seq) {
  std::array<std::uint8_t, kGcmNonceSize> n{};
  std::memcpy(n.data(), k.iv.data(), 4);
  for (int i = 0; i < 8; ++i) n[4 + i] = static_cast<std::uint8_t>(seq >> (8 * i));
  return n;
}

}  // namespace

std::optional<Bytes> FrameWriter::seal(FrameType type, std::uint8_t flags, std::int64_t pts_us,
                                       ByteSpan body) {
  if (body.size() > kMaxFrameLength) return std::nullopt;
  const std::size_t length = kFrameHeaderSize + kPtsSize + body.size() + kGcmTagSize;
  if (length > kMaxFrameLength) return std::nullopt;

  Bytes out;
  out.reserve(kLengthFieldSize + length);
  put_u32(out, static_cast<std::uint32_t>(length));
  out.push_back(static_cast<std::uint8_t>(type));
  out.push_back(flags);
  out.push_back(0);
  out.push_back(0);
  put_u64(out, seq_);

  Bytes plain;
  plain.reserve(kPtsSize + body.size());
  put_u64(plain, static_cast<std::uint64_t>(pts_us));
  plain.insert(plain.end(), body.begin(), body.end());

  const auto nonce = make_nonce(keys_, seq_);
  const ByteSpan aad(out.data() + kLengthFieldSize, kFrameHeaderSize);
  const std::size_t ct_off = out.size();
  out.resize(ct_off + plain.size() + kGcmTagSize);
  if (!crypto_.aes256gcm_seal(keys_.key, nonce, aad, plain, out.data() + ct_off,
                              out.data() + ct_off + plain.size())) {
    return std::nullopt;
  }
  ++seq_;
  return out;
}

void FrameReader::push(ByteSpan data) {
  if (error_ != FrameError::None) return;
  // Compact consumed bytes so the buffer cannot grow without bound.
  if (pos_ > 0 && (pos_ >= 65536 || pos_ == buf_.size())) {
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos_));
    pos_ = 0;
  }
  buf_.insert(buf_.end(), data.begin(), data.end());
}

FrameReader::Status FrameReader::fail(FrameError e) noexcept {
  error_ = e;
  buf_.clear();
  pos_ = 0;
  return Status::Error;
}

FrameReader::Status FrameReader::next(Frame& out) {
  if (error_ != FrameError::None) return Status::Error;
  const std::size_t avail = buf_.size() - pos_;
  if (avail < kLengthFieldSize) return Status::NeedMore;

  const std::uint8_t* p = buf_.data() + pos_;
  const std::uint32_t length = get_u32(p);
  // Validate the length as soon as it is known so a hostile peer cannot make us
  // buffer megabytes before being rejected.
  if (length > kMaxFrameLength) return fail(FrameError::TooLarge);
  if (length < kMinFrameLength) return fail(FrameError::TooSmall);
  if (avail < kLengthFieldSize + length) return Status::NeedMore;

  const std::uint8_t* hdr = p + kLengthFieldSize;
  const std::uint8_t type = hdr[0];
  if (type < 1 || type > 5) return fail(FrameError::BadType);
  if (hdr[2] != 0 || hdr[3] != 0) return fail(FrameError::BadReserved);
  const std::uint64_t seq = get_u64(hdr + 4);
  if (seq != seq_) return fail(FrameError::BadSeq);

  const std::size_t ct_len = length - kFrameHeaderSize - kGcmTagSize;  // >= 8
  const std::uint8_t* ct = hdr + kFrameHeaderSize;
  const std::uint8_t* tag = ct + ct_len;

  Bytes plain(ct_len);
  const auto nonce = make_nonce(keys_, seq);
  if (!crypto_.aes256gcm_open(keys_.key, nonce, ByteSpan(hdr, kFrameHeaderSize),
                              ByteSpan(ct, ct_len), ByteSpan(tag, kGcmTagSize), plain.data())) {
    return fail(FrameError::AuthFailed);
  }

  out.type = static_cast<FrameType>(type);
  out.flags = hdr[1];
  out.seq = seq;
  out.pts_us = static_cast<std::int64_t>(get_u64(plain.data()));
  out.body.assign(plain.begin() + kPtsSize, plain.end());

  ++seq_;
  pos_ += kLengthFieldSize + length;
  return Status::Frame;
}

}  // namespace phonecam
