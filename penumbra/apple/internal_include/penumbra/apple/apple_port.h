#ifndef PENUMBRA_APPLE_APPLE_PORT_H_
#define PENUMBRA_APPLE_APPLE_PORT_H_

#include <CoreFoundation/CoreFoundation.h>

#include <functional>
#include <memory>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/audio_session_attachment.h"
#include "penumbra/apple/capability_provider.h"
#include "penumbra/apple/caption_preferences.h"
#include "penumbra/apple/sample_buffer_player.h"
#include "penumbra/apple/sample_buffer_session.h"
#include "penumbra/http_stream/http_byte_stream_provider.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player.h"

namespace penumbra::apple {

using SampleBufferSessionFactory =
    std::function<absl::StatusOr<std::unique_ptr<SampleBufferSession>>(
        bool has_video, bool has_audio)>;
using ApplePortLog = std::function<void(LogLevel, std::string_view)>;
using OutputChangeObserverFactory =
    std::function<std::shared_ptr<void>(std::function<void()> changed)>;

struct SoftwareVideoDecoding {
  std::vector<CodecId> codecs;
  SoftwareVideoDecoderFactory factory;
};

struct ApplePortOptions {
  SampleBufferSessionFactory session_factory;
  SoftwareVideoDecoding software_video;
  AudioSessionFactory audio_session_factory;
  std::shared_ptr<HttpTransport> transport;
  std::shared_ptr<const PlatformProbe> probe;
  OutputChangeObserverFactory output_change_observer_factory;
  std::shared_ptr<CaptionDisplaySource> caption_display;
  std::shared_ptr<UrlPlayerProvider> url_player_provider;
  SampleBufferPlayerOptions player_options;
  HttpByteStreamOptions http;
  BufferBudgets buffer_budgets;
  ApplePortLog log;
};

[[nodiscard]] absl::StatusOr<std::unique_ptr<Port>> CreateApplePort(
    ApplePortOptions options = {});

[[nodiscard]] CFTypeRef GetApplePlayerDisplayLayer(const Player& player);

[[nodiscard]] absl::Status InjectApplePlayerErrorForTesting(Player& player,
                                                            PortError error);

}

#endif
