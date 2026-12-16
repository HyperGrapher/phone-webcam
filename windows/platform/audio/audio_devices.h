// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

#include "phonecam/core/av_sync.h"

namespace phonecam {

struct AudioEndpoint {
  std::wstring id;
  std::wstring name;  // friendly name, for example "CABLE Input (VB-Audio Virtual Cable)"
};

/// Active playback (render) or recording (capture) endpoints. The calling thread needs COM initialised.
std::vector<AudioEndpoint> list_audio_endpoints(bool capture);

struct MicSetupInfo {
  MicSetupResult result;
  std::wstring render_id;  // endpoint to write to when state != CableMissing
};
/// Looks at the endpoints and decides whether VB-CABLE is installed and renamed.
MicSetupInfo check_mic_setup();

/// Output devices the PC sound can be captured from: active playback endpoints except VB-CABLE.
std::vector<AudioEndpoint> list_loopback_candidates();
/// Endpoint id of the Windows default playback device (where meetings play), empty if none.
std::wstring default_render_id();

std::string to_utf8(const std::wstring& w);

}  // namespace phonecam
