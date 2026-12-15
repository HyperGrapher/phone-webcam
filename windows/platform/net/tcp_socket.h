// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace phonecam {

/// Blocking Winsock TCP client socket with timeouts. One owner thread.
class TcpSocket {
 public:
  TcpSocket() = default;
  ~TcpSocket() { close(); }
  TcpSocket(const TcpSocket&) = delete;
  TcpSocket& operator=(const TcpSocket&) = delete;

  /// host is an IPv4 address or name. Returns false on failure or timeout.
  bool connect(const std::string& host, std::uint16_t port, int timeout_ms);
  bool send_all(const std::uint8_t* data, std::size_t n);
  /// >0 bytes read, 0 = timeout with no data, -1 = closed or error.
  int recv_some(std::uint8_t* buf, std::size_t cap, int timeout_ms);
  void close();
  bool is_open() const { return sock_ != ~static_cast<std::uintptr_t>(0); }

 private:
  std::uintptr_t sock_ = ~static_cast<std::uintptr_t>(0);  // INVALID_SOCKET
};

}  // namespace phonecam
