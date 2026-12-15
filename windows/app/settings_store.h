// SPDX-License-Identifier: MIT
#pragma once
// settings.json in %APPDATA%\PhoneCam, plus pairing helpers that touch DPAPI and the RNG.
#include <optional>
#include <string>

#include "phonecam/core/pairing.h"
#include "phonecam/core/settings.h"

namespace phonecam {

class SettingsStore {
 public:
  SettingsStore();
  /// Never fails: a missing or damaged file gives default (unpaired) settings.
  Settings load() const;
  /// Writes via a temporary file so a crash cannot leave half a file.
  bool save(const Settings& s) const;

 private:
  std::wstring path_;
};

/// The pairing key, unprotected. nullopt if unpaired or the blob cannot be opened (another Windows user).
std::optional<PairKey> pair_key_of(const Settings& s);

/// Makes a fresh pairing key (keeping this PC's id, creating one on first use), stores it protected in
/// `s`, forgets the old phone, and returns what the QR code must carry. Does not save to disk.
std::optional<PairingInfo> create_pairing(Settings& s);

/// Forgets key and phone. This PC's id stays.
void clear_pairing(Settings& s);

}  // namespace phonecam
