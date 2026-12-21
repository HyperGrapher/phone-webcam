// SPDX-License-Identifier: MIT
#include "camera_check.h"

#include <atomic>
#include <string>
#include <thread>

namespace phonecam {

namespace {

std::atomic<bool> g_checking{false};

// Runs the tool next to our exe and returns what it printed (UTF-8).
bool run_tool(std::string* out) {
  wchar_t exe[MAX_PATH] = L"";
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring path = exe;
  path = path.substr(0, path.find_last_of(L'\\') + 1) + L"PhoneCamCheck.exe";

  SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE read = nullptr, write = nullptr;
  if (!CreatePipe(&read, &write, &inherit, 0)) return false;
  SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = write;
  si.hStdError = write;
  PROCESS_INFORMATION pi{};
  std::wstring command = L"\"" + path + L"\"";
  wchar_t temp[MAX_PATH] = L"";
  GetTempPathW(MAX_PATH, temp);  // where the tool saves its picture
  const BOOL started = CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                      nullptr, temp, &si, &pi);
  CloseHandle(write);
  if (!started) {
    CloseHandle(read);
    return false;
  }
  // The tool gives up on frames after a few seconds; this is the backstop for a hung driver.
  std::thread watchdog([process = pi.hProcess] {
    if (WaitForSingleObject(process, 30'000) == WAIT_TIMEOUT) TerminateProcess(process, 1);
  });
  char buf[512];
  DWORD n = 0;
  while (ReadFile(read, buf, sizeof(buf), &n, nullptr) && n > 0) out->append(buf, n);
  watchdog.join();
  CloseHandle(read);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

}  // namespace

bool camera_installed() {
  wchar_t dll[32768];
  DWORD size = sizeof(dll);
  if (RegGetValueW(HKEY_CLASSES_ROOT, L"CLSID\\{D9CE2A4D-D6D3-4F7C-9B73-5E262521EF68}\\InprocServer32", nullptr,
                   RRF_RT_REG_SZ, nullptr, dll, &size) != ERROR_SUCCESS ||
      GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) {
    return false;
  }
  return RegGetValueW(HKEY_CLASSES_ROOT, L"CLSID\\{860BB310-5D01-11d0-BD3B-00A0C911CE86}\\Instance\\PhoneCam",
                      L"CLSID", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

void run_camera_check() {
  if (g_checking.exchange(true)) return;
  std::thread([] {
    std::string output;
    std::wstring text;
    if (run_tool(&output)) {
      const int n = MultiByteToWideChar(CP_UTF8, 0, output.data(), static_cast<int>(output.size()), nullptr, 0);
      text.resize(static_cast<std::size_t>(n));
      MultiByteToWideChar(CP_UTF8, 0, output.data(), static_cast<int>(output.size()), text.data(), n);
      text += L"\nIf a browser or video app does not list PhoneCam, close it completely and open it again "
              L"(Chrome and Edge keep their camera list until restarted).";
    } else {
      text = L"PhoneCamCheck.exe was not found next to PhoneCam.exe. Unzip the whole folder again.";
    }
    MessageBoxW(nullptr, text.c_str(), L"PhoneCam: camera check", MB_ICONINFORMATION | MB_SETFOREGROUND);
    g_checking = false;
  }).detach();
}

}  // namespace phonecam
