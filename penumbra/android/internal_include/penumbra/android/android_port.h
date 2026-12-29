#ifndef PENUMBRA_ANDROID_ANDROID_PORT_H_
#define PENUMBRA_ANDROID_ANDROID_PORT_H_

#include <functional>
#include <memory>
#include <string_view>

#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/android/video_sink.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::android {

class CaptionSettingsSource;

struct AndroidPortDependencies {
  std::shared_ptr<PlatformProbe> probe;
  std::shared_ptr<CaptionSettingsSource> caption_settings;
  std::shared_ptr<CodecPlatform> video_codecs;
  std::shared_ptr<AudioCodecPlatform> audio_codecs;
  std::shared_ptr<AudioTrackPlatform> audio_tracks;
  std::shared_ptr<HttpTransport> transport;
  std::function<absl::StatusOr<std::unique_ptr<VsyncSource>>()> vsync;
  std::shared_ptr<CodecSequence> video_sequence;
  std::shared_ptr<CodecSequence> audio_sequence;
  std::function<std::unique_ptr<AudioPacer>()> audio_pacer;
  std::function<void(LogLevel, std::string_view)> log;
  DeviceMemorySignals memory;
};

[[nodiscard]] absl::StatusOr<std::unique_ptr<Port>> CreateAndroidPort(
    AndroidPortDependencies dependencies);

}

#endif
