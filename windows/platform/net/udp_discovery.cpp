// SPDX-License-Identifier: MIT
#include "udp_discovery.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#include <set>

#ifndef SIO_UDP_CONNRESET  // not in every SDK's mstcpip.h
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

#include "../common/clock.h"
#include "adapters.h"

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

std::optional<DiscoveryHit> discover_phone(const Id& pc_id, std::optional<Id> only_phone, int timeout_ms,
                                           std::uint16_t port) {
  ensure_wsa();
  SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) return std::nullopt;
  BOOL on = TRUE;
  setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof(on));
  // An ICMP "port unreachable" for one of the broadcasts must not fail a later recvfrom.
  BOOL report_reset = FALSE;
  DWORD returned = 0;
  WSAIoctl(s, SIO_UDP_CONNRESET, &report_reset, sizeof(report_reset), nullptr, 0, &returned, nullptr, nullptr);
  sockaddr_in any{};
  any.sin_family = AF_INET;
  any.sin_addr.s_addr = htonl(INADDR_ANY);
  if (::bind(s, reinterpret_cast<sockaddr*>(&any), sizeof(any)) != 0) {
    closesocket(s);
    return std::nullopt;
  }

  // Limited broadcast leaves through only one adapter (a VPN or virtual one can swallow it), so also
  // send to each subnet broadcast address, which is routed to its own adapter. One socket serves all.
  const Bytes query = make_discovery_query(pc_id);
  std::set<std::string> targets{"255.255.255.255"};
  for (const auto& a : local_ipv4_addresses()) targets.insert(a.broadcast);
  for (const auto& t : targets) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    if (InetPtonA(AF_INET, t.c_str(), &to.sin_addr) != 1) continue;
    sendto(s, reinterpret_cast<const char*>(query.data()), static_cast<int>(query.size()), 0,
           reinterpret_cast<sockaddr*>(&to), sizeof(to));
  }

  const std::int64_t deadline = steady_us() + static_cast<std::int64_t>(timeout_ms) * 1000;
  std::optional<DiscoveryHit> hit;
  while (!hit) {
    const std::int64_t left_us = deadline - steady_us();
    if (left_us <= 0) break;
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(s, &rd);
    timeval tv{static_cast<long>(left_us / 1'000'000), static_cast<long>(left_us % 1'000'000)};
    if (select(0, &rd, nullptr, nullptr, &tv) <= 0) break;
    std::uint8_t buf[256];
    sockaddr_in from{};
    int fromlen = sizeof(from);
    const int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fromlen);
    if (n <= 0) continue;
    auto reply = parse_discovery_reply(ByteSpan(buf, static_cast<std::size_t>(n)));
    if (!reply) continue;
    if (only_phone && !constant_time_equal(*only_phone, reply->phone_id)) continue;
    char ip[INET_ADDRSTRLEN];
    if (!InetNtopA(AF_INET, &from.sin_addr, ip, sizeof(ip))) continue;
    hit = DiscoveryHit{ip, std::move(*reply)};
  }
  closesocket(s);
  return hit;
}

}  // namespace phonecam
