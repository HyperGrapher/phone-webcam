// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

namespace phonecam {

struct LocalAddress {
  std::string ip;         // dotted IPv4
  std::string broadcast;  // subnet broadcast address
};

/// IPv4 addresses of the up, non-loopback adapters that are not link-local (169.254.x.x).
std::vector<LocalAddress> local_ipv4_addresses();

}  // namespace phonecam
