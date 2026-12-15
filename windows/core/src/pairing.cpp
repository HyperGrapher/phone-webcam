// SPDX-License-Identifier: MIT
#include "phonecam/core/pairing.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace phonecam {
namespace {

constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int b64_value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '-') return 62;
  if (c == '_') return 63;
  return -1;
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool is_unreserved(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
         c == '.' || c == '_' || c == '~';
}

// Valid UTF-8 check (shortest forms, no surrogates, at most U+10FFFF).
bool valid_utf8(std::string_view s) {
  std::size_t i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t n = 0;
    std::uint32_t cp = 0, min = 0;
    if (c < 0x80) { ++i; continue; }
    else if ((c & 0xE0) == 0xC0) { n = 1; cp = c & 0x1F; min = 0x80; }
    else if ((c & 0xF0) == 0xE0) { n = 2; cp = c & 0x0F; min = 0x800; }
    else if ((c & 0xF8) == 0xF0) { n = 3; cp = c & 0x07; min = 0x10000; }
    else return false;
    if (i + n >= s.size()) return false;
    for (std::size_t k = 1; k <= n; ++k) {
      const unsigned char d = static_cast<unsigned char>(s[i + k]);
      if ((d & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (d & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i += n + 1;
  }
  return true;
}

}  // namespace

std::string base64url_encode(ByteSpan d) {
  std::string out;
  std::size_t i = 0;
  for (; i + 2 < d.size(); i += 3) {
    const std::uint32_t v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
    out += kB64[v >> 18];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += kB64[v & 63];
  }
  if (i + 1 == d.size()) {
    const std::uint32_t v = d[i] << 16;
    out += kB64[v >> 18];
    out += kB64[(v >> 12) & 63];
  } else if (i + 2 == d.size()) {
    const std::uint32_t v = (d[i] << 16) | (d[i + 1] << 8);
    out += kB64[v >> 18];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
  }
  return out;
}

std::optional<Bytes> base64url_decode(std::string_view t) {
  if (t.size() % 4 == 1) return std::nullopt;
  Bytes out;
  std::uint32_t acc = 0;
  int bits = 0;
  for (char c : t) {
    const int v = b64_value(c);
    if (v < 0) return std::nullopt;
    acc = (acc << 6) | static_cast<std::uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<std::uint8_t>((acc >> bits) & 0xFF));
    }
  }
  if (bits > 0 && (acc & ((1u << bits) - 1)) != 0) return std::nullopt;  // non-canonical tail
  return out;
}

std::string percent_encode(std::string_view s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (is_unreserved(c)) {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

std::optional<std::string> percent_decode(std::string_view t) {
  std::string out;
  for (std::size_t i = 0; i < t.size(); ++i) {
    if (t[i] != '%') {
      out += t[i];
      continue;
    }
    if (i + 2 >= t.size()) return std::nullopt;
    const int a = hex_value(t[i + 1]), b = hex_value(t[i + 2]);
    if (a < 0 || b < 0) return std::nullopt;
    out += static_cast<char>(a * 16 + b);
    i += 2;
  }
  if (!valid_utf8(out)) return std::nullopt;
  return out;
}

std::string to_hex(ByteSpan d) {
  static const char* hex = "0123456789abcdef";
  std::string s;
  for (auto b : d) {
    s += hex[b >> 4];
    s += hex[b & 15];
  }
  return s;
}

std::optional<Bytes> from_hex(std::string_view t) {
  if (t.size() % 2) return std::nullopt;
  Bytes out;
  for (std::size_t i = 0; i < t.size(); i += 2) {
    const int a = hex_value(t[i]), b = hex_value(t[i + 1]);
    if (a < 0 || b < 0) return std::nullopt;
    out.push_back(static_cast<std::uint8_t>(a * 16 + b));
  }
  return out;
}

std::string make_pairing_uri(const PairingInfo& p) {
  std::string hosts;
  for (std::size_t i = 0; i < p.ips.size(); ++i) {
    if (i) hosts += ',';
    hosts += p.ips[i];
  }
  return "phonecam://pair?v=1&pc=" + base64url_encode(p.pc_id) + "&k=" + base64url_encode(p.key) +
         "&n=" + percent_encode(p.pc_name) + "&h=" + hosts;
}

std::optional<PairingInfo> parse_pairing_uri(std::string_view text) {
  constexpr std::string_view prefix = "phonecam://pair?";
  while (!text.empty() && (text.front() == ' ' || text.front() == '\n' || text.front() == '\r')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\n' || text.back() == '\r')) text.remove_suffix(1);
  if (text.substr(0, prefix.size()) != prefix) return std::nullopt;
  text.remove_prefix(prefix.size());

  std::string v, pc, k, n, h;
  while (!text.empty()) {
    const auto amp = text.find('&');
    const auto part = text.substr(0, amp);
    text = amp == std::string_view::npos ? std::string_view{} : text.substr(amp + 1);
    const auto eq = part.find('=');
    if (eq == std::string_view::npos) continue;
    const auto key = part.substr(0, eq);
    const auto val = std::string(part.substr(eq + 1));
    if (key == "v") v = val;
    else if (key == "pc") pc = val;
    else if (key == "k") k = val;
    else if (key == "n") { auto d = percent_decode(val); if (!d) return std::nullopt; n = *d; }
    else if (key == "h") h = val;
  }
  if (v != "1") return std::nullopt;
  const auto pcb = base64url_decode(pc);
  const auto kb = base64url_decode(k);
  if (!pcb || !kb || pcb->size() != kIdSize || kb->size() != 32) return std::nullopt;

  PairingInfo info;
  std::copy(pcb->begin(), pcb->end(), info.pc_id.begin());
  std::copy(kb->begin(), kb->end(), info.key.begin());
  info.pc_name = n;
  std::string_view hs = h;
  while (!hs.empty()) {
    const auto comma = hs.find(',');
    const auto ip = hs.substr(0, comma);
    hs = comma == std::string_view::npos ? std::string_view{} : hs.substr(comma + 1);
    if (!ip.empty()) info.ips.emplace_back(ip);
  }
  return info;
}

Bytes make_discovery_query(const Id& pc_id) {
  Bytes q = {'P', 'C', 'A', 'M', '?'};
  q.insert(q.end(), pc_id.begin(), pc_id.end());
  return q;
}

std::optional<DiscoveryReply> parse_discovery_reply(ByteSpan p) {
  constexpr std::size_t fixed = 5 + kIdSize + 2;
  if (p.size() < fixed || p.size() > fixed + 64) return std::nullopt;
  if (std::memcmp(p.data(), "PCAM!", 5) != 0) return std::nullopt;
  DiscoveryReply r;
  std::copy(p.begin() + 5, p.begin() + 5 + kIdSize, r.phone_id.begin());
  r.port = static_cast<std::uint16_t>(p[5 + kIdSize] | (p[5 + kIdSize + 1] << 8));
  r.name.assign(reinterpret_cast<const char*>(p.data() + fixed), p.size() - fixed);
  if (!valid_utf8(r.name) || r.port == 0) return std::nullopt;
  return r;
}

}  // namespace phonecam
