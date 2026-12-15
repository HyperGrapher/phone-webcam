// SPDX-License-Identifier: MIT
#pragma once
// Pairing QR text, discovery packets and small encoders (spec: "Pairing, discovery and session rules").
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "phonecam/core/bytes.h"
#include "phonecam/core/handshake.h"

namespace phonecam {

inline constexpr std::uint16_t kPhonePort = 47110;
inline constexpr std::uint16_t kDiscoveryPort = 47111;

std::string base64url_encode(ByteSpan data);  // no padding
std::optional<Bytes> base64url_decode(std::string_view text);
std::string percent_encode(std::string_view utf8);  // keeps A-Z a-z 0-9 - . _ ~
std::optional<std::string> percent_decode(std::string_view text);
std::string to_hex(ByteSpan data);
std::optional<Bytes> from_hex(std::string_view text);

struct PairingInfo {
  Id pc_id{};
  PairKey key{};
  std::string pc_name;
  std::vector<std::string> ips;
};

std::string make_pairing_uri(const PairingInfo& info);
/// nullopt for any text that is not a valid v1 pairing code.
std::optional<PairingInfo> parse_pairing_uri(std::string_view text);

inline constexpr std::size_t kDiscoveryQuerySize = 5 + kIdSize;
Bytes make_discovery_query(const Id& pc_id);

struct DiscoveryReply {
  Id phone_id{};
  std::uint16_t port = 0;
  std::string name;
};
/// nullopt unless the packet is a well-formed reply (magic, size, name at most 64 bytes of UTF-8).
std::optional<DiscoveryReply> parse_discovery_reply(ByteSpan packet);

}  // namespace phonecam
