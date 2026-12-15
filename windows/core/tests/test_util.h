#pragma once
#include <nlohmann/json.hpp>

#include <fstream>
#include <stdexcept>
#include <string>

#include "phonecam/core/bytes.h"
#include "phonecam/core/crypto.h"

namespace testutil {

/// Crypto backend under test: BCrypt on Windows, OpenSSL elsewhere.
const phonecam::ICrypto& crypto();

inline phonecam::Bytes unhex(const std::string& s) {
  phonecam::Bytes out;
  for (std::size_t i = 0; i + 1 < s.size(); i += 2)
    out.push_back(static_cast<std::uint8_t>(std::stoi(s.substr(i, 2), nullptr, 16)));
  return out;
}

template <std::size_t N>
std::array<std::uint8_t, N> unhex_array(const std::string& s) {
  auto b = unhex(s);
  if (b.size() != N) throw std::runtime_error("bad vector length");
  std::array<std::uint8_t, N> a;
  std::copy(b.begin(), b.end(), a.begin());
  return a;
}

inline nlohmann::json load(const char* name) {
  std::ifstream f(std::string(PHONECAM_VECTORS_DIR) + "/" + name);
  if (!f) throw std::runtime_error(std::string("cannot open vector file ") + name);
  return nlohmann::json::parse(f);
}

}  // namespace testutil
