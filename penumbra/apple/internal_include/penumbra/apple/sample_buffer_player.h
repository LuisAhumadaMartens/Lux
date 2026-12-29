#ifndef PENUMBRA_APPLE_SAMPLE_BUFFER_PLAYER_H_
#define PENUMBRA_APPLE_SAMPLE_BUFFER_PLAYER_H_

#include <cstddef>
#include <functional>
#include <memory>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/audio_session_attachment.h"
#include "penumbra/apple/sample_buffer_session.h"
#include "penumbra/apple/sample_buffer_video_feed.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"

namespace penumbra::apple {

using SoftwareVideoDecoderFactory =
    std::function<absl::StatusOr<std::unique_ptr<Decoder>>(
        const StreamConfig& config, SeekTicket ticket,
        std::shared_ptr<DecoderCallbacks> callbacks)>;

struct SampleBufferPlayerOptions {
  TimeDelta enqueue_ahead = TimeDelta::FromMilliseconds(500);
  TimeDelta audio_preroll = TimeDelta::FromMilliseconds(200);
  size_t video_samples_per_grant = 30;
  size_t audio_samples_per_grant = 48;
  size_t software_frames_ahead = 8;
  SampleBufferVideoFeedConfig feed;
};

struct SampleBufferPlayerDependencies {
  std::unique_ptr<SampleBufferSession> session;
  std::shared_ptr<ControlTaskRunner> control;
  SampleBufferPlayerOptions options;
  AudioSessionFactory audio_session;
  SoftwareVideoDecoderFactory software_video_decoder;
  std::function<bool(const StreamInfo&)> accepts_video_configuration = nullptr;
};

[[nodiscard]] bool SampleBufferPlayerKeepsPictureShape(const StreamInfo& from,
                                                       const StreamInfo& to);

[[nodiscard]] bool SampleBufferPlayerChangesInPlace(const StreamInfo& from,
                                                    const StreamInfo& to);

[[nodiscard]] absl::StatusOr<std::unique_ptr<Player>> CreateSampleBufferPlayer(
    const PlayerConfig& config, std::shared_ptr<PlayerCallbacks> callbacks,
    SampleBufferPlayerDependencies dependencies);

[[nodiscard]] absl::Status InjectSampleBufferPlayerErrorForTesting(
    Player& player, PortError error);

}

#endif
