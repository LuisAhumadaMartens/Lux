#ifndef UMBRA_PLAYER_TRACKS_H_
#define UMBRA_PLAYER_TRACKS_H_

#include <cstdint>
#include <string>

namespace umbra::player {

enum class AudioTrackKind : std::uint8_t {
  kMain,
  kAlternative,
  kDescriptions,
  kCommentary,
  kDub,
  kSign,
  kEmergency,
  kCaptions,
  kSubtitles,
  kMetadata
};

enum class VideoTrackKind : std::uint8_t {
  kMain,
  kAlternative,
  kDescriptions,
  kCommentary,
  kEmergency,
  kCaptions,
  kSubtitles,
  kSign,
  kMetadata
};

enum class VideoCodecFamily : std::uint8_t {
  kUnknown,
  kH264,
  kHevc,
  kAv1,
  kVp9,
  kVp8,
  kTheora
};

enum class VideoDynamicRange : std::uint8_t { kSdr, kPq, kHlg, kDolbyVision };

struct AudioTrack {
  std::string id;
  AudioTrackKind kind = AudioTrackKind::kMain;
  std::string label;
  std::string language;
  bool enabled = false;
};

struct VideoTrack {
  std::string id;
  VideoTrackKind kind = VideoTrackKind::kMain;
  std::string label;
  std::string language;
  bool selected = false;
  std::int32_t height = 0;
  std::int64_t bitrate_bps = 0;
  std::string codec;
  std::int32_t width = 0;
  double frame_rate = 0;
  VideoCodecFamily codec_family = VideoCodecFamily::kUnknown;
  VideoDynamicRange dynamic_range = VideoDynamicRange::kSdr;
  bool playable = true;
};

}

#endif
