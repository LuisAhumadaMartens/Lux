#ifndef TEST_UMBRA_PLAYER_CAPTION_CONFORMANCE_FIXTURE_H_
#define TEST_UMBRA_PLAYER_CAPTION_CONFORMANCE_FIXTURE_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/player/text_track.h"

namespace umbra::player::internal::test {

enum class Container { kTs, kProgressiveMp4, kFragmentedMp4 };
enum class VideoCodec { kH264, kHevc };

struct WvttSample {
  std::vector<std::uint8_t> data;
  std::uint32_t duration_milliseconds = 0;
  std::uint32_t description = 1;
};

struct DecodedCaptionTrack {
  std::vector<TextCue> text_cues;
  std::vector<BitmapCue> bitmap_cues;
};

double CaptionFrameSeconds(Container container, std::size_t index);
std::map<std::string, std::vector<TextCue>> DecodeScriptedCaptions(
    Container container, VideoCodec codec);
std::map<std::string, std::vector<TextCue>> DecodeMp4WebVtt(
    Container container);
std::vector<TextCue> DecodeMp4WebVttSamples(
    Container container, std::string_view header, std::string_view source_label,
    const std::vector<WvttSample>& samples,
    const std::vector<std::vector<std::uint8_t>>& more_descriptions = {});
std::vector<TextCue> DecodeHlsWebVtt(std::string_view segment);
std::vector<TextCue> DecodeDashWebVtt(std::string_view segment);
std::map<std::string, DecodedCaptionTrack> DecodeMp4Imsc(
    Container container, std::string_view document);
std::map<std::string, std::vector<TextCue>> DecodeMatroskaSubRip();
std::map<std::string, std::vector<TextCue>> DecodeMatroskaAss();

}

#endif
