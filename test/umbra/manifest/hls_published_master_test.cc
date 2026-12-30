#include <absl/status/statusor.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/codec_string.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/ids.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::manifest {
namespace {

std::filesystem::path PublishedDirectory() {
  return std::filesystem::path(LUX_MANIFEST_FIXTURE_DIR) / "published";
}

std::vector<std::string> PublishedMasters() {
  std::vector<std::string> entries;
  std::error_code error;
  std::filesystem::directory_iterator file(PublishedDirectory(), error);
  const std::filesystem::directory_iterator end;
  while (!error && file != end) {
    if (file->path().extension() == ".m3u8") {
      entries.push_back(file->path().stem().string());
    }
    file.increment(error);
  }
  if (error) {
    entries.clear();
  }
  std::ranges::sort(entries);
  return entries;
}

std::string ReadPublished(const std::string& name) {
  std::ifstream file(PublishedDirectory() / name);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::string_view YesNo(bool value) { return value ? "yes" : "no"; }

std::string_view TypeName(RenditionType type) {
  switch (type) {
    case RenditionType::kVideo:
      return "video";
    case RenditionType::kAudio:
      return "audio";
    case RenditionType::kSubtitles:
      return "subtitles";
    case RenditionType::kClosedCaptions:
      return "closed-captions";
  }
  return "unknown";
}

std::string_view TypeName(penumbra::StreamType type) {
  switch (type) {
    case penumbra::StreamType::kVideo:
      return "video";
    case penumbra::StreamType::kAudio:
      return "audio";
    case penumbra::StreamType::kText:
      return "text";
  }
  return "unknown";
}

std::string_view RoleName(Role role) {
  switch (role) {
    case Role::kMain:
      return "main";
    case Role::kAlternate:
      return "alternate";
    case Role::kSupplementary:
      return "supplementary";
    case Role::kCommentary:
      return "commentary";
    case Role::kDub:
      return "dub";
    case Role::kEmergency:
      return "emergency";
    case Role::kCaption:
      return "caption";
    case Role::kSubtitle:
      return "subtitle";
    case Role::kDescription:
      return "description";
    case Role::kEnhancedAudioIntelligibility:
      return "enhanced-audio-intelligibility";
    case Role::kSign:
      return "sign";
  }
  return "unknown";
}

void AppendText(std::ostream& out, std::string_view name,
                const std::optional<std::string>& value) {
  if (value.has_value()) {
    out << ' ' << name << "=\"" << *value << '"';
  }
}

void AppendList(std::ostream& out, std::string_view name,
                const std::vector<std::string>& values) {
  if (values.empty()) {
    return;
  }
  out << ' ' << name << '=';
  std::string_view separator;
  for (const std::string& value : values) {
    out << separator << '"' << value << '"';
    separator = ",";
  }
}

void AppendFlags(std::ostream& out, bool is_default, bool autoselect,
                 bool forced) {
  out << " default=" << YesNo(is_default) << " autoselect=" << YesNo(autoselect)
      << " forced=" << YesNo(forced);
}

void AppendRendition(std::ostream& out, const HlsRendition& rendition) {
  out << "rendition type=" << TypeName(rendition.type) << " group=\""
      << rendition.group_id << "\" name=\"" << rendition.name << '"';
  AppendText(out, "language", rendition.language);
  AppendText(out, "associated_language", rendition.associated_language);
  AppendText(out, "in_stream_id", rendition.in_stream_id);
  AppendText(out, "channels", rendition.channels);
  AppendList(out, "characteristics", rendition.characteristics);
  AppendText(out, "playlist", rendition.uri);
  AppendFlags(out, rendition.is_default, rendition.autoselect,
              rendition.forced);
  out << '\n';
}

void AppendFormat(std::ostream& out, const Track& track) {
  const auto* video = std::get_if<VideoTrackFormat>(&track.format);
  if (video == nullptr) {
    return;
  }
  if (video->width != 0 || video->height != 0) {
    out << " size=" << video->width << 'x' << video->height;
  }
  if (video->frame_rate.has_value()) {
    out << " frame_rate=" << video->frame_rate->numerator() << '/'
        << video->frame_rate->denominator();
  }
}

void AppendExtension(std::ostream& out, const HlsTrackExtension& extension) {
  AppendText(out, "video_group", extension.video_group);
  AppendText(out, "audio_group", extension.audio_group);
  AppendText(out, "subtitle_group", extension.subtitle_group);
  AppendText(out, "closed_captions_group", extension.closed_captions_group);
  AppendText(out, "associated_language", extension.associated_language);
  AppendText(out, "in_stream_id", extension.in_stream_id);
  AppendList(out, "characteristics", extension.characteristics);
  AppendList(out, "channels", extension.channels);
  AppendList(out, "embedded_audio", extension.embedded_audio_declarations);
  if (extension.i_frames_only) {
    out << " i_frames_only=yes";
  }
  if (extension.muxed_audio) {
    out << " muxed_audio=yes";
  }
}

void AppendTrack(std::ostream& out, std::string_view kind, const Track& track) {
  out << kind << " id=" << track.id.Value();
  const std::optional<IndexLocation>& location = track.segments.Location();
  if (location.has_value()) {
    out << " playlist=\"" << location->uri << '"';
  }
  if (track.bandwidth_bps.has_value()) {
    out << " bandwidth=" << *track.bandwidth_bps;
  }
  if (track.average_bandwidth_bps.has_value()) {
    out << " average_bandwidth=" << *track.average_bandwidth_bps;
  }
  if (!track.codecs.empty()) {
    out << " codecs=";
    std::string_view separator;
    for (const codec::CodecDescription& description : track.codecs) {
      out << separator << codec::FormatCodecString(description);
      separator = ",";
    }
  }
  AppendFormat(out, track);
  if (const auto* extension =
          std::get_if<HlsTrackExtension>(&track.extension)) {
    AppendExtension(out, *extension);
  }
  if (!track.allowed_audio.empty()) {
    out << " allowed_audio=";
    std::string_view separator;
    for (const SwitchingSetId& set : track.allowed_audio) {
      out << separator << set.Value();
      separator = ",";
    }
  }
  out << '\n';
}

void AppendSet(std::ostream& out, const SwitchingSet& set) {
  out << "set id=" << set.id.Value() << " type=" << TypeName(set.type);
  if (!set.language.empty()) {
    out << " language=\"" << set.language << '"';
  }
  if (!set.label.empty()) {
    out << " label=\"" << set.label << '"';
  }
  if (set.channels.channel_count != 0) {
    out << " channels=" << set.channels.channel_count;
  }
  if (set.channels.object_based) {
    out << " object_based=yes";
  }
  if (!set.roles.empty()) {
    out << " roles=";
    std::string_view separator;
    for (const Role role : set.roles) {
      out << separator << RoleName(role);
      separator = ",";
    }
  }
  if (set.type != penumbra::StreamType::kVideo) {
    AppendFlags(out, set.is_default, set.autoselect, set.forced);
  }
  out << '\n';
  for (const auto& track : set.tracks) {
    AppendTrack(out, "track", *track);
  }
}

std::string Model(const Presentation& presentation) {
  std::ostringstream out;
  out << "presentation type="
      << (presentation.type == PresentationType::kDynamic ? "dynamic"
                                                          : "static")
      << " periods=" << presentation.periods.size();
  if (presentation.hls.has_value()) {
    out << " independent_segments="
        << YesNo(presentation.hls->independent_segments);
    if (presentation.hls->program_id.has_value()) {
      out << " program_id=" << *presentation.hls->program_id;
    }
    out << '\n';
    for (const HlsRendition& rendition : presentation.hls->renditions) {
      AppendRendition(out, rendition);
    }
  } else {
    out << " hls=absent\n";
  }
  for (const auto& period : presentation.periods) {
    for (const auto& set : period->switching_sets) {
      AppendSet(out, *set);
    }
    for (const auto& track : period->trick_play) {
      AppendTrack(out, "trick_play", *track);
    }
  }
  return out.str();
}

TEST(PublishedHlsMasterFixturesTest, ListsEveryMetadataFixture) {
  EXPECT_FALSE(PublishedMasters().empty());
}

class PublishedHlsMasterTest : public ::testing::TestWithParam<std::string> {};

TEST_P(PublishedHlsMasterTest, MatchesTheExpectedPresentationModel) {
  const std::string playlist = ReadPublished(GetParam() + ".m3u8");
  ASSERT_FALSE(playlist.empty());
  const std::string expected = ReadPublished(GetParam() + ".golden");
  ASSERT_FALSE(expected.empty());
  const absl::StatusOr<Presentation> parsed = ParseHlsPlaylist(playlist);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(Model(*parsed), expected);
}

INSTANTIATE_TEST_SUITE_P(ConformanceManifest, PublishedHlsMasterTest,
                         ::testing::ValuesIn(PublishedMasters()));

}
}
