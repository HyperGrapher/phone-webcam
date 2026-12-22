// SPDX-License-Identifier: MIT
// A fake phone that accepts the connection and then never reads: sending must give up, and
// PhoneLink::stop() must return quickly.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdio>
#include <vector>

#include "link/phone_link.h"
#include "net/tcp_socket.h"

namespace {
int failures = 0;
void check(bool ok, const char* what) {
  std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
  if (!ok) ++failures;
}
}  // namespace

int main() {
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

  // The kernel completes connections from the backlog, so nothing ever has to accept or read them.
  SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int len = sizeof(addr);
  if (bind(listener, reinterpret_cast<sockaddr*>(&addr), len) != 0 || listen(listener, 4) != 0 ||
      getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
    return 1;
  }
  const std::uint16_t port = ntohs(addr.sin_port);

  {
    phonecam::TcpSocket sock;
    check(sock.connect("127.0.0.1", port, 1000), "connect");
    const std::vector<std::uint8_t> block(1 << 20);
    bool sent = true;
    ULONGLONG last_call_ms = 0;
    for (int i = 0; sent && i < 256; ++i) {  // until both socket buffers are full
      const ULONGLONG t = GetTickCount64();
      sent = sock.send_all(block.data(), block.size());
      last_call_ms = GetTickCount64() - t;
    }
    check(!sent && sock.send_timed_out(), "sending to a peer that never reads times out");
    check(last_call_ms < 5000, "and does so within a few seconds");
  }

  {
    phonecam::PhoneLink link;
    phonecam::LinkConfig config;
    config.manual_host = "127.0.0.1";
    config.port = port;
    link.start(config);
    Sleep(500);  // inside the handshake, waiting for an answer that never comes
    const ULONGLONG t = GetTickCount64();
    link.stop();
    check(GetTickCount64() - t < 3000, "PhoneLink::stop() returns within 3 s");
  }

  closesocket(listener);
  WSACleanup();
  return failures ? 1 : 0;
}
