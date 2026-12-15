#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "benchmark/benchmark.h"
#include "umbra/player/webvtt_parser.h"
#include "umbra/text/ttml_parser.h"

namespace umbra::text {
namespace {

std::string Timestamp(std::size_t seconds, std::string_view separator) {
  return absl::StrCat(absl::Dec(seconds / 3600, absl::kZeroPad2), ":",
                      absl::Dec((seconds / 60) % 60, absl::kZeroPad2), ":",
                      absl::Dec(seconds % 60, absl::kZeroPad2), separator,
                      "000");
}

std::string WebVtt(std::size_t cues) {
  std::string input = "WEBVTT\n\n";
  for (std::size_t i = 0; i < cues; ++i) {
    absl::StrAppend(&input, "cue-", i, "\n", Timestamp(i * 3, "."), " --> ",
                    Timestamp((i * 3) + 2, "."),
                    " line:90% align:center\n<b>Speaker</b>: line one of cue ",
                    i, "\n<i>second</i> line &amp; markup\n\n");
  }
  return input;
}

std::string Ttml(std::size_t cues) {
  std::string input =
      "<tt xmlns='http://www.w3.org/ns/ttml' "
      "xmlns:tts='http://www.w3.org/ns/ttml#styling' "
      "xml:lang='en'><head><styling><style xml:id='s1' "
      "tts:color='white'/></styling><layout><region xml:id='r1' "
      "tts:origin='10% 80%' tts:extent='80% 15%'/></layout></head>"
      "<body><div>";
  for (std::size_t i = 0; i < cues; ++i) {
    absl::StrAppend(&input, "<p region='r1' style='s1' begin='",
                    Timestamp(i * 3, "."), "' end='",
                    Timestamp((i * 3) + 2, "."), "'>Line one of cue ", i,
                    "<br/><span tts:fontStyle='italic'>second</span> line"
                    "</p>");
  }
  input.append("</div></body></tt>");
  return input;
}

void ParseWebVtt(benchmark::State& state) {
  const auto cues = static_cast<std::size_t>(state.range(0));
  const std::string input = WebVtt(cues);
  for (auto _ : state) {
    static_cast<void>(_);
    const auto result = player::WebVttParser::Parse(input);
    if (result.cues.size() != cues) {
      state.SkipWithError("parse dropped cues");
      return;
    }
    benchmark::DoNotOptimize(result.cues.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(input.size()));
}

BENCHMARK(ParseWebVtt)->Arg(100)->Arg(1000)->Arg(10000);

void ParseTtmlDocument(benchmark::State& state) {
  const std::string input = Ttml(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    static_cast<void>(_);
    const auto parsed = ParseTtml(input);
    if (!parsed.ok()) {
      state.SkipWithError("parse failed");
      return;
    }
    benchmark::DoNotOptimize(parsed->text_cues.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(input.size()));
}

BENCHMARK(ParseTtmlDocument)->Arg(100)->Arg(1000)->Arg(10000);

}
}
