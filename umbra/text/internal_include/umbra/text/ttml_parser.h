#ifndef UMBRA_TEXT_TTML_PARSER_H_
#define UMBRA_TEXT_TTML_PARSER_H_

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/player/text_track.h"
#include "umbra/text/png_decoder.h"

namespace umbra::text {

struct TtmlParserOptions {
  std::size_t max_document_bytes = 4194304;
  std::size_t max_depth = 64;
  std::size_t max_nodes = 100000;
  std::size_t max_cues = 10000;
  std::size_t max_bitmap_bytes = 67108864;
  double sample_time_offset = 0.0;
  std::optional<double> implicit_end;
  std::map<std::string, std::string, std::less<>> images;
  PngDecoder png_decoder = nullptr;
};

struct TtmlDocument {
  std::vector<player::TextCue> text_cues;
  std::vector<player::BitmapCue> bitmap_cues;
  bool undecodable_image = false;
};

[[nodiscard]] absl::StatusOr<TtmlDocument> ParseTtml(
    std::string_view document, const TtmlParserOptions& options = {});

}

#endif
