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
  /// Never fails. A damaged or missing file is replaced by the backup of the last good save, else by
  /// default (unpaired) settings. `damaged`, if given, is set when the file was there but unreadable.
  Settings load(bool* damaged = nullptr) const;
  /// Writes via a flushed temporary file so a crash or power cut cannot leave half a file, and keeps
  /// the previous good file as settings.json.bak.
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
