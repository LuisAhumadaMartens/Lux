#include "umbra/pipeline/stream_configuration.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace umbra::pipeline {
namespace {

bool SameVideoInfo(const penumbra::VideoInfo& a, const penumbra::VideoInfo& b) {
  return a.coded_width == b.coded_width && a.coded_height == b.coded_height &&
         a.display_width == b.display_width &&
         a.display_height == b.display_height &&
         a.sample_aspect_ratio == b.sample_aspect_ratio &&
         a.frame_rate == b.frame_rate && a.color == b.color &&
         a.hdr_static_metadata == b.hdr_static_metadata &&
         a.dolby_vision == b.dolby_vision && a.rotation == b.rotation;
}

bool SameAudioInfo(const penumbra::AudioInfo& a, const penumbra::AudioInfo& b) {
  return a.sample_rate == b.sample_rate && a.channel_count == b.channel_count &&
         a.channel_mask == b.channel_mask && a.sample_format == b.sample_format;
}

}

std::int32_t VideoTrackHeight(const penumbra::VideoInfo& format) {
  const std::int32_t height = penumbra::UprightHeight(format);
  if (height > 0) {
    return height;
  }
  return penumbra::SwapsAxes(format.rotation) ? format.coded_width
                                              : format.coded_height;
}

bool SameStreamConfiguration(const penumbra::StreamInfo& a,
                             const penumbra::StreamInfo& b) {
  if (a.codec != b.codec || a.codec_string != b.codec_string ||
      !std::ranges::equal(a.codec_config.span(), b.codec_config.span()) ||
      a.nal_unit_framing != b.nal_unit_framing ||
      a.nal_length_size != b.nal_length_size ||
      a.aac_framing != b.aac_framing || a.time_base != b.time_base ||
      a.language != b.language || a.type() != b.type()) {
    return false;
  }
  if (const auto* video = std::get_if<penumbra::VideoInfo>(&a.format)) {
    return SameVideoInfo(*video, std::get<penumbra::VideoInfo>(b.format));
  }
  if (const auto* audio = std::get_if<penumbra::AudioInfo>(&a.format)) {
    return SameAudioInfo(*audio, std::get<penumbra::AudioInfo>(b.format));
  }
  return true;
}

bool ContinuousStreamConfiguration(const penumbra::StreamInfo& a,
                                   const penumbra::StreamInfo& b) {
  if (a.codec != b.codec || a.type() != b.type() ||
      !std::ranges::equal(a.codec_config.span(), b.codec_config.span()) ||
      a.nal_unit_framing != b.nal_unit_framing ||
      a.nal_length_size != b.nal_length_size ||
      a.aac_framing != b.aac_framing) {
    return false;
  }
  if (const auto* video = std::get_if<penumbra::VideoInfo>(&a.format)) {
    return SameVideoInfo(*video, std::get<penumbra::VideoInfo>(b.format));
  }
  if (const auto* audio = std::get_if<penumbra::AudioInfo>(&a.format)) {
    return SameAudioInfo(*audio, std::get<penumbra::AudioInfo>(b.format));
  }
  return true;
}

std::string CapabilityMimeType(const penumbra::StreamInfo& stream) {
  std::string_view media_type = "audio/mp4";
  if (stream.type() == penumbra::StreamType::kVideo) {
    media_type = "video/mp4";
  } else if (stream.codec == penumbra::CodecId::kMp3) {
    media_type = "audio/mpeg";
  }
  return absl::StrCat(media_type, "; codecs=\"", stream.codec_string, "\"");
}

penumbra::OutputMode SampleOutputMode(
    const penumbra::CapabilityProvider* capabilities,
    const penumbra::StreamInfo& stream) {
  if (capabilities == nullptr ||
      stream.type() != penumbra::StreamType::kVideo) {
    return penumbra::OutputMode::kTexture;
  }
  const auto answer =
      capabilities->QueryDecoding({.stream = stream,
                                   .mime_type = CapabilityMimeType(stream),
                                   .key_system = {},
                                   .encryption_scheme = std::nullopt,
                                   .hdr_format = {},
                                   .bitrate = 0});
  const bool punch_out_only = answer.ok() && answer->supported &&
                              !answer->output_modes.texture &&
                              answer->output_modes.punch_out;
  return punch_out_only ? penumbra::OutputMode::kPunchOut
                        : penumbra::OutputMode::kTexture;
}

}
