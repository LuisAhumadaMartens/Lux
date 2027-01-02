#include "fixture_source.h"

#include <cstdint>

#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/tracks.h"

namespace umbra::player::test {
namespace {

penumbra::StreamConfig VideoStream() {
  penumbra::StreamConfig config;
  config.info.track_id = kVideoTrack;
  config.info.codec = penumbra::CodecId::kH264;
  config.info.codec_string = "avc1.64001f";
  config.info.time_base = penumbra::Rational::Of(1, 1000);
  penumbra::VideoInfo video;
  video.coded_width = video.display_width = 640;
  video.coded_height = video.display_height = 360;
  config.info.format = video;
  return config;
}

penumbra::StreamConfig AudioStream() {
  auto config = VideoStream();
  config.info.track_id = kAudioTrack;
  config.info.codec = penumbra::CodecId::kAac;
  config.info.format =
      penumbra::AudioInfo{.sample_rate = 48000,
                          .channel_count = 2,
                          .channel_mask = 3,
                          .sample_format = penumbra::SampleFormat::kF32};
  return config;
}

}

base::ErrorDetail DetailFor(base::ErrorCode code) {
  const auto* entry = base::FindError(code);
  return {code, entry->category, entry->severity, entry->retryable,
          {},   nullptr};
}

pipeline::SourceDescription FixtureSourceDescription(int64_t duration_ms) {
  pipeline::SourceDescription description;
  description.streams = {VideoStream(), AudioStream()};
  description.audio_tracks = {{.id = "audio-en",
                               .kind = AudioTrackKind::kMain,
                               .label = "English",
                               .language = "en",
                               .enabled = true},
                              {.id = "audio-es",
                               .kind = AudioTrackKind::kAlternative,
                               .label = "Spanish",
                               .language = "es",
                               .enabled = false}};
  description.video_tracks = {{.id = "video-low",
                               .kind = VideoTrackKind::kMain,
                               .label = "360p",
                               .language = {},
                               .selected = true,
                               .height = 360,
                               .bitrate_bps = 500000,
                               .codec = "avc1.64001f",
                               .width = 640,
                               .frame_rate = 30,
                               .codec_family = VideoCodecFamily::kH264,
                               .dynamic_range = VideoDynamicRange::kSdr,
                               .playable = true},
                              {.id = "video-high",
                               .kind = VideoTrackKind::kAlternative,
                               .label = "720p",
                               .language = {},
                               .selected = false,
                               .height = 720,
                               .bitrate_bps = 1500000,
                               .codec = "avc1.64001f",
                               .width = 1280,
                               .frame_rate = 30,
                               .codec_family = VideoCodecFamily::kH264,
                               .dynamic_range = VideoDynamicRange::kSdr,
                               .playable = true}};
  description.duration = penumbra::MediaTime::FromMilliseconds(duration_ms);
  return description;
}

}
