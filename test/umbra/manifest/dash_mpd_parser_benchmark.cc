#include <cstddef>
#include <cstdint>
#include <string>

#include "absl/strings/str_cat.h"
#include "benchmark/benchmark.h"
#include "umbra/manifest/dash_mpd_parser.h"

namespace umbra::manifest {
namespace {

std::string TimelineMpd(std::size_t segments, std::size_t representations) {
  std::string xml = absl::StrCat(
      "<?xml version='1.0'?>\n<MPD xmlns='urn:mpeg:dash:schema:mpd:2011' "
      "type='static' mediaPresentationDuration='PT",
      (segments * 4),
      "S' minBufferTime='PT2S' "
      "profiles='urn:mpeg:dash:profile:isoff-live:2011'>\n"
      "<Period id='1'><AdaptationSet contentType='video' "
      "mimeType='video/mp4' segmentAlignment='true'>\n"
      "<SegmentTemplate timescale='1000' "
      "initialization='init-$RepresentationID$.mp4' "
      "media='seg-$RepresentationID$-$Time$.m4s'><SegmentTimeline>\n");
  for (std::size_t i = 0; i < segments; ++i) {
    absl::StrAppend(&xml, "<S t='", (i * 4000), "' d='4000'/>\n");
  }
  xml.append("</SegmentTimeline></SegmentTemplate>\n");
  for (std::size_t r = 0; r < representations; ++r) {
    absl::StrAppend(&xml, "<Representation id='v", r,
                    "' codecs='avc1.64001f' bandwidth='",
                    (300000 + (r * 250000)), "' width='", (640 + (r * 64)),
                    "' height='", (360 + (r * 36)), "' frameRate='30'/>\n");
  }
  xml.append("</AdaptationSet></Period></MPD>\n");
  return xml;
}

void ParseTimelineSegments(benchmark::State& state) {
  const std::string xml =
      TimelineMpd(static_cast<std::size_t>(state.range(0)), 4);
  for (auto _ : state) {
    static_cast<void>(_);
    const auto parsed = ParseDashMpd(xml);
    if (!parsed.ok()) {
      state.SkipWithError("parse failed");
      return;
    }
    benchmark::DoNotOptimize(parsed->periods.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(xml.size()));
}

BENCHMARK(ParseTimelineSegments)->Arg(100)->Arg(1000)->Arg(10000);

void ParseRepresentationLadder(benchmark::State& state) {
  const std::string xml =
      TimelineMpd(30, static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    static_cast<void>(_);
    const auto parsed = ParseDashMpd(xml);
    if (!parsed.ok()) {
      state.SkipWithError("parse failed");
      return;
    }
    benchmark::DoNotOptimize(parsed->periods.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(xml.size()));
}

BENCHMARK(ParseRepresentationLadder)->Arg(4)->Arg(16)->Arg(64);

}
}
