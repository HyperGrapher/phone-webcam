// SPDX-License-Identifier: MIT
// CI check for the camera's shared objects: lowers itself to low integrity (like a sandboxed
// browser process) and verifies that the frames can be read but not written, while the objects a
// camera filter has to use stay usable. Run it while a sender (PhoneCamTestSender) is running.
#include <windows.h>
#include <sddl.h>

#include <cstdio>

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
  std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++failures;
}

bool can_map(const char* name, DWORD access) {
  HANDLE h = OpenFileMappingA(access, FALSE, name);
  if (h) CloseHandle(h);
  return h != nullptr;
}

bool lower_to_low_integrity() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_DEFAULT | TOKEN_QUERY, &token)) return false;
  PSID low = nullptr;
  bool ok = false;
  if (ConvertStringSidToSidA("S-1-16-4096", &low)) {
    TOKEN_MANDATORY_LABEL label{};
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    label.Label.Sid = low;
    ok = SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(low)) != 0;
    LocalFree(low);
  }
  CloseHandle(token);
  return ok;
}

}  // namespace

int main() {
  const char* frames = "PhoneCam/SharedMemory";
  expect(can_map(frames, FILE_MAP_WRITE), "a sender is running (normal integrity can open the frames)");
  if (failures) return 1;
  if (!lower_to_low_integrity()) {
    std::printf("FAIL: could not lower the integrity level (%lu)\n", GetLastError());
    return 1;
  }
  expect(can_map(frames, FILE_MAP_READ), "low integrity can read the frames");
  expect(!can_map(frames, FILE_MAP_WRITE), "low integrity cannot open the frames for write");
  expect(!can_map(frames, WRITE_DAC), "low integrity cannot change the frames' permissions");
  expect(can_map("PhoneCam/ReceiverMemory", FILE_MAP_WRITE), "low integrity can report it is watching");
  HANDLE mutex = OpenMutexA(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, "PhoneCam/NamedMutex");
  expect(mutex != nullptr, "low integrity can use the lock");
  if (mutex) CloseHandle(mutex);
  HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, "PhoneCam/Frame0");
  expect(event != nullptr, "low integrity can wait for new frames");
  if (event) CloseHandle(event);
  return failures ? 1 : 0;
}
