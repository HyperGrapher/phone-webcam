// SPDX-License-Identifier: MIT
#include <doctest/doctest.h>

#include "phonecam/core/av_sync.h"
#include "phonecam/core/caps.h"

using namespace phonecam;

TEST_CASE("audio target follows the video delay, offset and limits") {
  CHECK(audio_target_ms(20, 0) == 43);    // 20 + 33 + 40 - 50
  CHECK(audio_target_ms(100, 0) == 123);
  CHECK(audio_target_ms(100, 50) == 173);
  CHECK(audio_target_ms(100, -50) == 73);
  CHECK(audio_target_ms(0, -200) == kMinAudioTargetMs);
  CHECK(audio_target_ms(1000, 200) == kMaxAudioTargetMs);
}

TEST_CASE("VB-CABLE detection") {
  const std::vector<std::string> speakers{"Speakers (Realtek Audio)", "Headphones (USB)"};
  const std::vector<std::string> mics{"Microphone (Realtek Audio)"};
  CHECK(classify_mic_setup(speakers, mics).state == MicSetup::CableMissing);

  auto cable_play = speakers;
  cable_play.push_back("CABLE Input (VB-Audio Virtual Cable)");
  auto cable_rec = mics;
  cable_rec.push_back("CABLE Output (VB-Audio Virtual Cable)");
  const auto raw = classify_mic_setup(cable_play, cable_rec);
  CHECK(raw.state == MicSetup::NeedsRename);
  CHECK(raw.render_name == "CABLE Input (VB-Audio Virtual Cable)");
  CHECK(raw.capture_name == "CABLE Output (VB-Audio Virtual Cable)");

  auto renamed = mics;
  renamed.push_back("PhoneMic Output (VB-Audio Virtual Cable)");
  const auto ok = classify_mic_setup(cable_play, renamed);
  CHECK(ok.state == MicSetup::Ready);
  CHECK(ok.capture_name == "PhoneMic Output (VB-Audio Virtual Cable)");

  // Only one half installed (driver half-removed): not usable.
  CHECK(classify_mic_setup(cable_play, mics).state == MicSetup::CableMissing);
  CHECK(classify_mic_setup(speakers, cable_rec).state == MicSetup::CableMissing);
  // Case does not matter.
  CHECK(classify_mic_setup(cable_play, {"phonemic OUTPUT (VB-Audio Virtual Cable)"}).state == MicSetup::Ready);
}

TEST_CASE("only 48 kHz mono phone audio is played") {
  PhoneCaps c;
  CHECK(audio_format_supported(c));  // no audio at all
  c.has_audio = true;
  c.audio_rate = 48000;
  c.audio_channels = 1;
  CHECK(audio_format_supported(c));
  c.audio_channels = 2;
  CHECK_FALSE(audio_format_supported(c));
  c.audio_channels = 1;
  c.audio_rate = 44100;
  CHECK_FALSE(audio_format_supported(c));
}
