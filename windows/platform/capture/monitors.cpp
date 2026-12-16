// SPDX-License-Identifier: MIT
#include "monitors.h"

#include <windows.h>

#include <dxgi.h>

#include "../common/com_ptr.h"

namespace phonecam {

std::vector<MonitorInfo> list_monitors() {
  std::vector<MonitorInfo> out;
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.PutVoid()))) return out;
  for (UINT a = 0;; ++a) {
    ComPtr<IDXGIAdapter1> adapter;
    if (factory->EnumAdapters1(a, adapter.Put()) == DXGI_ERROR_NOT_FOUND) break;
    for (UINT o = 0;; ++o) {
      ComPtr<IDXGIOutput> output;
      if (adapter->EnumOutputs(o, output.Put()) == DXGI_ERROR_NOT_FOUND) break;
      DXGI_OUTPUT_DESC d{};
      if (FAILED(output->GetDesc(&d)) || !d.AttachedToDesktop) continue;
      MonitorInfo m;
      m.adapter = static_cast<int>(a);
      m.output = static_cast<int>(o);
      m.device = d.DeviceName;
      m.rect = {d.DesktopCoordinates.left, d.DesktopCoordinates.top, d.DesktopCoordinates.right,
                d.DesktopCoordinates.bottom};
      MONITORINFO mi{sizeof(mi)};
      m.primary = GetMonitorInfoW(d.Monitor, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY);
      out.push_back(std::move(m));
    }
  }
  return out;
}

}  // namespace phonecam
