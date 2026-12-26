#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>

#include "penumbra/interface/shared_bytes.h"
#include "umbra/demux/mp4_box.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"
#include "umbra/pipeline/dash_index_resolver.h"

namespace {

void ParseWebm(umbra::fetch::IndexResolver& resolver,
               std::span<const std::uint8_t> input) {
  if (input.size() < 2) {
    return;
  }
  const auto payload = input.subspan(2);
  const std::size_t split = std::min(
      (static_cast<std::size_t>(input[0]) << 8U) | input[1], payload.size());
  const auto init = payload.first(split);
  const auto cues = payload.subspan(split);
  const std::string url = "https://example.test/video.webm";
  umbra::manifest::IndexLocation location;
  location.source =
      umbra::manifest::IndexLocation::Source::kDashSegmentIndexBox;
  location.uri = url;
  location.byte_range = umbra::manifest::ByteRange{
      .offset = static_cast<std::int64_t>(split),
      .length = static_cast<std::int64_t>(cues.size())};
  location.init_section = umbra::manifest::InitSection{
      .uri = url,
      .byte_range =
          umbra::manifest::ByteRange{
              .offset = 0, .length = static_cast<std::int64_t>(split)},
      .key_index = std::nullopt};
  static_cast<void>(resolver.ParseIndex(location, url,
                                        penumbra::SharedBytes::Copy(cues),
                                        penumbra::SharedBytes::Copy(init)));
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size >
      static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) {
    return 0;
  }
  const std::span<const std::uint8_t> input(data, size);
  const auto resolver = umbra::pipeline::CreateDashIndexResolver();
  umbra::manifest::IndexLocation location;
  location.source = umbra::manifest::IndexLocation::Source::kDashSegmentBase;
  static_cast<void>(resolver->ParseIndex(
      location, "https://example.test/video.mp4",
      penumbra::SharedBytes::Copy(input), penumbra::SharedBytes()));
  ParseWebm(*resolver, input);

  std::size_t offset = 0;
  while (offset < input.size()) {
    const auto remaining = input.subspan(offset);
    const auto header = umbra::demux::ParseBoxHeader(remaining);
    if (!header.ok() || header->total_size == 0 ||
        header->total_size > remaining.size()) {
      break;
    }
    const auto box_size = static_cast<std::size_t>(header->total_size);
    if (header->type == umbra::demux::kBoxSidx) {
      location.source =
          umbra::manifest::IndexLocation::Source::kDashSegmentIndexBox;
      location.byte_range = umbra::manifest::ByteRange{
          .offset = static_cast<std::int64_t>(offset),
          .length = static_cast<std::int64_t>(box_size)};
      location.index_range_exact = true;
      static_cast<void>(resolver->ParseIndex(
          location, "https://example.test/video.mp4",
          penumbra::SharedBytes::Copy(remaining.first(box_size)),
          penumbra::SharedBytes()));
    }
    offset += box_size;
  }
  return 0;
}
