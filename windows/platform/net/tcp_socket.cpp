// SPDX-License-Identifier: MIT
#include "tcp_socket.h"

#include <winsock2.h>
#include <ws2tcpip.h>

namespace phonecam {
namespace {
void ensure_wsa() {
  static const bool ok = [] {
    WSADATA d;
    return WSAStartup(MAKEWORD(2, 2), &d) == 0;
  }();
  (void)ok;
}
}  // namespace

bool TcpSocket::connect(const std::string& host, std::uint16_t port, int timeout_ms) {
  ensure_wsa();
  close();
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
    return false;
  }
  SOCKET s = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
  if (s == INVALID_SOCKET) {
    freeaddrinfo(res);
    return false;
  }
  u_long nb = 1;
  ioctlsocket(s, FIONBIO, &nb);
  int rc = ::connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
  freeaddrinfo(res);
  if (rc == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) {
    closesocket(s);
    return false;
  }
  if (rc == SOCKET_ERROR) {
    fd_set wr, ex;
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    FD_SET(s, &wr);
    FD_SET(s, &ex);
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    const int n = select(0, nullptr, &wr, &ex, &tv);
    if (n <= 0 || !FD_ISSET(s, &wr)) {
      closesocket(s);
      return false;
    }
  }
  nb = 0;
  ioctlsocket(s, FIONBIO, &nb);
  BOOL on = TRUE;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
  const DWORD send_timeout = kSendTimeoutMs;
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&send_timeout), sizeof(send_timeout));
  send_timed_out_ = false;
  sock_ = static_cast<std::uintptr_t>(s);
  return true;
}

bool TcpSocket::send_all(const std::uint8_t* data, std::size_t n) {
  if (!is_open()) return false;
  const SOCKET s = static_cast<SOCKET>(sock_);
  const ULONGLONG started = GetTickCount64();
  while (n > 0) {
    const int sent = ::send(s, reinterpret_cast<const char*>(data),
                            static_cast<int>(n > 65536 ? 65536 : n), 0);
    // A trickle of accepted bytes must not extend the wait for ever.
    if ((sent <= 0 && WSAGetLastError() == WSAETIMEDOUT) || GetTickCount64() - started > kSendTimeoutMs) {
      send_timed_out_ = true;
      return false;
    }
    if (sent <= 0) return false;
    data += sent;
    n -= static_cast<std::size_t>(sent);
  }
  return true;
}

int TcpSocket::recv_some(std::uint8_t* buf, std::size_t cap, int timeout_ms) {
  if (!is_open()) return -1;
  const SOCKET s = static_cast<SOCKET>(sock_);
  fd_set rd;
  FD_ZERO(&rd);
  FD_SET(s, &rd);
  timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
  const int n = select(0, &rd, nullptr, nullptr, &tv);
  if (n < 0) return -1;
  if (n == 0) return 0;
  const int got = ::recv(s, reinterpret_cast<char*>(buf), static_cast<int>(cap), 0);
  return got > 0 ? got : -1;
}

void TcpSocket::close() {
  if (is_open()) {
    shutdown(static_cast<SOCKET>(sock_), SD_BOTH);
    closesocket(static_cast<SOCKET>(sock_));
    sock_ = ~static_cast<std::uintptr_t>(0);
  }
}

}  // namespace phonecam
