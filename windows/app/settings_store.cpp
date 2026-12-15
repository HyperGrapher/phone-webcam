// SPDX-License-Identifier: MIT
#include "settings_store.h"

#include <windows.h>
#include <shlobj.h>

#include <filesystem>
#include <fstream>
#include <sstream>

#include "../platform/net/adapters.h"
#include "../platform/security/secure_store.h"

namespace phonecam {
namespace {

std::string utf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::string computer_name() {
  wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1];
  DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
  if (!GetComputerNameW(buf, &n)) return "PC";
  std::string name = utf8(std::wstring(buf, n));
  if (name.size() > 64) name.resize(64);  // names are short; never emit a cut character
  return name;
}

}  // namespace

SettingsStore::SettingsStore() {
  PWSTR appdata = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata))) {
    path_ = std::wstring(appdata) + L"\\PhoneCam\\settings.json";
  }
  CoTaskMemFree(appdata);
}

Settings SettingsStore::load() const {
  if (path_.empty()) return {};
  std::ifstream f(std::filesystem::path(path_), std::ios::binary);
  if (!f) return {};
  std::stringstream ss;
  ss << f.rdbuf();
  return settings_from_json(ss.str()).value_or(Settings{});
}

bool SettingsStore::save(const Settings& s) const {
  if (path_.empty()) return false;
  const std::wstring dir = path_.substr(0, path_.find_last_of(L'\\'));
  CreateDirectoryW(dir.c_str(), nullptr);
  const std::wstring tmp = path_ + L".tmp";
  {
    std::ofstream f(std::filesystem::path(tmp), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const std::string text = settings_to_json(s);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!f) return false;
  }
  return MoveFileExW(tmp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::optional<PairKey> pair_key_of(const Settings& s) {
  if (!s.paired()) return std::nullopt;
  auto plain = dpapi_unprotect(s.key_blob);
  if (!plain || plain->size() != 32) return std::nullopt;
  PairKey k;
  std::copy(plain->begin(), plain->end(), k.begin());
  SecureZeroMemory(plain->data(), plain->size());
  return k;
}

std::optional<PairingInfo> create_pairing(Settings& s) {
  PairingInfo info;
  if (s.pc_id) {
    info.pc_id = *s.pc_id;
  } else if (!random_bytes(info.pc_id.data(), info.pc_id.size())) {
    return std::nullopt;
  }
  if (!random_bytes(info.key.data(), info.key.size())) return std::nullopt;
  auto blob = dpapi_protect(info.key);
  if (!blob) return std::nullopt;

  info.pc_name = computer_name();
  for (const auto& a : local_ipv4_addresses()) info.ips.push_back(a.ip);

  s.pc_id = info.pc_id;
  s.key_blob = std::move(*blob);
  s.pc_name = info.pc_name;
  s.phone_id.reset();
  s.phone_name.clear();
  s.last_host.clear();
  s.last_port = kPhonePort;
  return info;
}

void clear_pairing(Settings& s) {
  s.key_blob.clear();
  s.phone_id.reset();
  s.phone_name.clear();
  s.last_host.clear();
}

}  // namespace phonecam
