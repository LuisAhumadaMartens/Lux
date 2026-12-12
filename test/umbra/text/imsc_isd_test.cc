#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <ios>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/player/text_track.h"
#include "umbra/text/ttml_parser.h"

namespace umbra::text {
namespace {

std::string ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_IMSC_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

void WriteRuns(const std::vector<player::StyledTextRun>& runs,
               std::ostream& output) {
  std::string text;
  std::string flags;
  constexpr std::uint32_t kOpaqueWhite = 0xFFFFFFFFU;
  std::uint32_t colour = kOpaqueWhite;
  const auto flush = [&] {
    if (!text.empty()) {
      output << "text " << flags;
      if (colour != kOpaqueWhite) {
        output << ' ' << std::hex << std::setw(8) << std::setfill('0') << colour
               << std::dec << std::setfill(' ');
      }
      output << ' ' << std::quoted(text) << '\n';
      text.clear();
    }
  };
  for (const auto& run : runs) {
    if (run.text == "\n") {
      flush();
      output << "break\n";
      continue;
    }
    const std::string next_flags{run.bold ? 'b' : '-', run.italic ? 'i' : '-',
                                 run.underline ? 'u' : '-'};
    const auto next_colour =
        run.has_foreground_color ? run.foreground_argb : kOpaqueWhite;
    if (flags != next_flags || colour != next_colour) {
      flush();
      flags = next_flags;
      colour = next_colour;
    }
    text += run.text;
  }
  flush();
}

void WriteParagraph(const player::TextCue& cue, std::ostream& output) {
  output << "paragraph " << std::quoted(cue.region) << ' '
         << (cue.vertical ? 'v' : 'h') << ' '
         << (cue.right_to_left ? "rtl" : "ltr") << '\n';
  output << "align " << cue.alignment << '\n';
  if (!cue.snap_to_lines && (cue.position != 0.0 || cue.line != 0.0)) {
    const double x = cue.vertical ? cue.line : cue.position;
    const double y = cue.vertical ? cue.position : cue.line;
    output << "origin " << std::fixed << std::setprecision(6) << x << ' ' << y
           << '\n';
  }
  if (cue.size != 100.0) {
    output << "inline-size " << std::fixed << std::setprecision(6) << cue.size
           << '\n';
  }
  WriteRuns(cue.runs, output);
}

std::string ProjectCues(const std::vector<player::TextCue>& cues) {
  std::set<double> events{0.0};
  std::multimap<std::string_view, const player::TextCue*> ordered;
  for (const auto& cue : cues) {
    events.insert(cue.start_time);
    events.insert(cue.end_time);
    ordered.emplace(cue.region, &cue);
  }

  std::ostringstream timeline;
  timeline.imbue(std::locale::classic());
  timeline << std::setprecision(std::numeric_limits<double>::max_digits10);
  std::string previous;
  for (const double time : events) {
    std::ostringstream snapshot;
    snapshot.imbue(std::locale::classic());
    for (const auto& [region, cue] : ordered) {
      if (cue->start_time <= time && time < cue->end_time) {
        WriteParagraph(*cue, snapshot);
      }
    }
    std::string active = snapshot.str();
    if (time == 0.0 || active != previous) {
      timeline << "at " << time << '\n' << active;
      previous = std::move(active);
    }
  }
  return timeline.str();
}

class ImscIsdTest : public testing::TestWithParam<std::string> {};

TEST_P(ImscIsdTest, MatchesReferenceTextStructure) {
  const std::string source = ReadFixture(GetParam() + ".ttml");
  ASSERT_FALSE(source.empty()) << GetParam();
  const std::string reference = ReadFixture(GetParam() + ".isd");
  ASSERT_FALSE(reference.empty()) << GetParam();
  const auto parsed = ParseTtml(source);
  ASSERT_TRUE(parsed.ok()) << parsed.status();

  EXPECT_EQ(ProjectCues(parsed->text_cues), reference);
}

INSTANTIATE_TEST_SUITE_P(
    W3cImsc1, ImscIsdTest,
    testing::Values(
        "BasicTiming001", "BeginDur001", "Br001", "Color001", "Color002",
        "Color003", "Color004", "Color005", "Color007", "Color008", "Color009",
        "Direction001", "Direction003", "Direction005", "Display001",
        "Display002", "Display004", "Extent001", "Extent002", "FontStyle001",
        "FontStyle002", "FontStyle003", "FontWeight001", "FontWeight002",
        "MediaParTiming001", "Origin002", "TextAlign001", "TextAlign002",
        "TextAlign003", "TextAlign004", "TextAlign005", "TextAlign006",
        "TextDecoration003", "TextDecoration007", "idrefs-style-001",
        "region-run-style", "region-timing", "textalign-center-001",
        "textalign-end-001", "textalign-left-001", "textalign-right-001",
        "textalign-start-001", "WritingMode002", "WritingMode003",
        "WritingMode007", "WritingMode009", "writing-mode-tbrl-001"),
    [](const testing::TestParamInfo<std::string>& info) {
      std::string name = info.param;
      std::ranges::replace(name, '-', '_');
      return name;
    });

}
}
