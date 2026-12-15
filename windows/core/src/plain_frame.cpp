// SPDX-License-Identifier: MIT
#include "phonecam/core/plain_frame.h"

namespace phonecam {
namespace {
void put_le(Bytes& b, std::uint64_t v, int n) {
  for (int i = 0; i < n; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
std::uint64_t get_le(const std::uint8_t* p, int n) {
  std::uint64_t v = 0;
  for (int i = n - 1; i >= 0; --i) v = (v << 8) | p[i];
  return v;
}
}  // namespace

std::optional<Bytes> PlainFrameWriter::seal(FrameType type, std::uint8_t flags,
                                            std::int64_t pts_us, ByteSpan body) {
  const std::size_t length = kPlainMinFrameLength + body.size();
  if (length > kMaxFrameLength) return std::nullopt;
  Bytes out;
  out.reserve(kLengthFieldSize + length);
  put_le(out, length, 4);
  out.push_back(static_cast<std::uint8_t>(type));
  out.push_back(flags);
  out.push_back(0);
  out.push_back(0);
  put_le(out, seq_, 8);
  put_le(out, static_cast<std::uint64_t>(pts_us), 8);
  out.insert(out.end(), body.begin(), body.end());
  ++seq_;
  return out;
}

void PlainFrameReader::push(ByteSpan data) {
  if (error_ != FrameError::None) return;
  if (pos_ > 0 && (pos_ >= 65536 || pos_ == buf_.size())) {
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos_));
    pos_ = 0;
  }
  buf_.insert(buf_.end(), data.begin(), data.end());
}

PlainFrameReader::Status PlainFrameReader::fail(FrameError e) noexcept {
  error_ = e;
  buf_.clear();
  pos_ = 0;
  return Status::Error;
}

PlainFrameReader::Status PlainFrameReader::next(Frame& out) {
  if (error_ != FrameError::None) return Status::Error;
  const std::size_t avail = buf_.size() - pos_;
  if (avail < kLengthFieldSize) return Status::NeedMore;
  const std::uint8_t* p = buf_.data() + pos_;
  const auto length = static_cast<std::size_t>(get_le(p, 4));
  if (length > kMaxFrameLength) return fail(FrameError::TooLarge);
  if (length < kPlainMinFrameLength) return fail(FrameError::TooSmall);
  if (avail < kLengthFieldSize + length) return Status::NeedMore;

  const std::uint8_t* hdr = p + kLengthFieldSize;
  const std::uint8_t type = hdr[0];
  if (type < 1 || type > 5) return fail(FrameError::BadType);
  if (hdr[2] != 0 || hdr[3] != 0) return fail(FrameError::BadReserved);
  const std::uint64_t seq = get_le(hdr + 4, 8);
  if (seq != seq_) return fail(FrameError::BadSeq);

  out.type = static_cast<FrameType>(type);
  out.flags = hdr[1];
  out.seq = seq;
  out.pts_us = static_cast<std::int64_t>(get_le(hdr + kFrameHeaderSize, 8));
  out.body.assign(hdr + kPlainMinFrameLength, hdr + length);
  ++seq_;
  pos_ += kLengthFieldSize + length;
  return Status::Frame;
}

}  // namespace phonecam
