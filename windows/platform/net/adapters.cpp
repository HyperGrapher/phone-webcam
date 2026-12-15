// SPDX-License-Identifier: MIT
#include "adapters.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <cstdint>
#include <memory>

namespace phonecam {

std::vector<LocalAddress> local_ipv4_addresses() {
  std::vector<LocalAddress> out;
  ULONG size = 16 * 1024;
  std::unique_ptr<unsigned char[]> buf;
  ULONG rc = ERROR_BUFFER_OVERFLOW;
  for (int attempt = 0; attempt < 3 && rc == ERROR_BUFFER_OVERFLOW; ++attempt) {
    buf.reset(new unsigned char[size]);
    rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                              nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.get()), &size);
  }
  if (rc != NO_ERROR) return out;

  for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.get()); a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
      const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
      const std::uint32_t ip = ntohl(sin->sin_addr.s_addr);
      if ((ip >> 16) == 0xA9FE) continue;  // 169.254.0.0/16 link-local
      const unsigned prefix = u->OnLinkPrefixLength;
      if (prefix == 0 || prefix > 32) continue;
      const std::uint32_t mask = prefix == 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> prefix);
      const std::uint32_t bcast = (ip & mask) | ~mask;
      in_addr ia{}, ib{};
      ia.s_addr = htonl(ip);
      ib.s_addr = htonl(bcast);
      char sa[INET_ADDRSTRLEN], sb[INET_ADDRSTRLEN];
      if (!InetNtopA(AF_INET, &ia, sa, sizeof(sa)) || !InetNtopA(AF_INET, &ib, sb, sizeof(sb))) continue;
      out.push_back({sa, sb});
    }
  }
  return out;
}

}  // namespace phonecam
