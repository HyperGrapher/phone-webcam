// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <optional>
#include <string>

#include "phonecam/core/handshake.h"
#include "phonecam/core/pairing.h"

namespace phonecam {

struct DiscoveryHit {
  std::string host;  // IPv4 the reply came from
  DiscoveryReply reply;
};

/// Broadcasts one discovery query (to 255.255.255.255 and each adapter's subnet broadcast) and waits up
/// to timeout_ms for a reply. Replies from a phone other than `only_phone` (when set) are ignored.
/// Returns early on the first valid reply.
std::optional<DiscoveryHit> discover_phone(const Id& pc_id, std::optional<Id> only_phone, int timeout_ms,
                                           std::uint16_t port = kDiscoveryPort);

}  // namespace phonecam
