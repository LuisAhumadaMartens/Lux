#ifndef PENUMBRA_INTERFACE_URL_PLAYER_TYPES_H_
#define PENUMBRA_INTERFACE_URL_PLAYER_TYPES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"

namespace penumbra {

struct UrlPlayerProtocols {
  bool hls = false;

  friend constexpr bool operator==(const UrlPlayerProtocols&,
                                   const UrlPlayerProtocols&) = default;
};

struct UrlPlayerFeatures {
  bool external_playback = false;
  bool interstitials = false;
  bool audio_selection = false;
  bool text_selection = false;
  bool video_ceiling = false;
  bool pitch_control = false;
  bool fast_seek = false;
  bool wall_clock = false;

  friend constexpr bool operator==(const UrlPlayerFeatures&,
                                   const UrlPlayerFeatures&) = default;
};

struct UrlPlayerCapabilities {
  bool supported = false;
  UrlPlayerProtocols protocols;
  UrlPlayerFeatures features;
  double minimum_rate = 1.0;
  double maximum_rate = 1.0;
  size_t max_players = 0;

  friend constexpr bool operator==(const UrlPlayerCapabilities&,
                                   const UrlPlayerCapabilities&) = default;
};

struct UrlPlayerConfig {
  int api_version = kApiVersion;
  SeekTicket initial_ticket = 1;
  std::string url;
  MediaTime start_position = MediaTime::Unknown();
  std::optional<VideoCeiling> video_ceiling;
  DisplaySettings display;
  bool allow_external_playback = false;
  bool preserves_pitch = true;
  double playback_rate = 1.0;
  bool present_interstitials = false;
};

struct UrlTrack {
  std::string id;
  std::string label;
  std::string language;
  bool descriptive = false;
  bool selected = false;

  friend bool operator==(const UrlTrack&, const UrlTrack&) = default;
};

struct UrlInterstitial {
  std::string id;
  MediaTime start = MediaTime::Unknown();
  TimeDelta duration = TimeDelta::Unknown();
  TimeDelta resume_offset = TimeDelta::Unknown();
  bool restrict_skip = false;
  bool restrict_jump = false;

  friend bool operator==(const UrlInterstitial&,
                         const UrlInterstitial&) = default;
};

struct UrlMediaDescription {
  Timeline timeline;
  bool live = false;
  std::vector<TimeRange> buffered;
  std::vector<UrlTrack> audio_tracks;
  std::vector<UrlTrack> text_tracks;
  int32_t video_width = 0;
  int32_t video_height = 0;
  std::optional<int64_t> zero_date_unix_micros;
  bool external_playback_active = false;
  std::vector<UrlInterstitial> interstitials;
  std::optional<std::string> active_interstitial_id = std::nullopt;
  MediaTime interstitial_time = MediaTime::Unknown();

  friend bool operator==(const UrlMediaDescription&,
                         const UrlMediaDescription&) = default;
};

}

#endif
