#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ios>
#include <iterator>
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

std::string ReadFixture(const std::string& name,
                        const char* directory = LUX_IMSC_FIXTURE_DIR) {
  std::ifstream stream(std::string(directory) + "/" + name, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

TEST(ImscCorpusTest, InventoryMatchesTheCheckedInFixtures) {
  std::istringstream inventory(ReadFixture("inventory.tsv"));
  std::set<std::string> sources;
  std::set<std::string> fixtures;
  std::size_t upstream_count = 0;
  std::string line;
  while (std::getline(inventory, line)) {
    SCOPED_TRACE(line);
    std::istringstream row(line);
    std::string source;
    std::string coverage;
    std::string evidence;
    std::string reason;
    ASSERT_TRUE(std::getline(row, source, '\t'));
    ASSERT_TRUE(std::getline(row, coverage, '\t'));
    ASSERT_TRUE(std::getline(row, evidence, '\t'));
    std::getline(row, reason);
    EXPECT_TRUE(sources.insert(source).second);
    const std::filesystem::path path(source);
    EXPECT_EQ(path.extension(), ".ttml");
    if (coverage != "local") {
      EXPECT_TRUE(source.starts_with("imsc1"));
      EXPECT_NE(source.find("/ttml/"), std::string::npos);
      ++upstream_count;
    }
    if (coverage == "excluded") {
      EXPECT_FALSE(reason.empty());
      EXPECT_TRUE(evidence == "retained" || evidence == "none");
    } else {
      EXPECT_TRUE(coverage == "compared" || coverage == "local");
      EXPECT_EQ(evidence, "projection");
      EXPECT_TRUE(reason.empty());
    }
    if (evidence != "none") {
      EXPECT_TRUE(fixtures.insert(path.stem().string()).second);
    }
  }
  EXPECT_EQ(upstream_count, 321U);
  std::set<std::string> inputs;
  std::set<std::string> snapshots;
  for (const auto& entry :
       std::filesystem::directory_iterator(LUX_IMSC_FIXTURE_DIR)) {
    const auto& path = entry.path();
    if (path.extension() == ".ttml") {
      inputs.insert(path.stem().string());
    } else if (path.extension() == ".isd") {
      snapshots.insert(path.stem().string());
    }
  }
  EXPECT_EQ(inputs, fixtures);
  EXPECT_EQ(snapshots, fixtures);
}

struct ProjectedRun {
  std::string flags;
  std::uint32_t colour;
  std::uint32_t background;
  std::string font;
  std::string size;
  std::string text;
  bool line_break;
  std::string emphasis;
};

std::string FormatPercent(double value) {
  std::ostringstream formatted;
  formatted.imbue(std::locale::classic());
  formatted << std::fixed << std::setprecision(6) << value;
  return formatted.str();
}

std::string DefaultFontSize(const std::string& source) {
  constexpr double kDefaultRows = 15.0;
  constexpr std::string_view kAttribute = "cellResolution=\"";
  double rows = kDefaultRows;
  const std::size_t found = source.find(kAttribute);
  if (found != std::string::npos) {
    std::istringstream resolution(source.substr(found + kAttribute.size()));
    double columns = 0.0;
    double parsed = 0.0;
    if (resolution >> columns >> parsed && parsed > 0.0) {
      rows = parsed;
    }
  }
  return FormatPercent(100.0 / rows);
}

std::string ProjectedSize(const player::StyledTextRun& run,
                          const std::string& default_size) {
  if (run.font_size <= 0.0) {
    return {};
  }
  const std::string formatted = FormatPercent(run.font_size);
  return formatted == default_size ? std::string() : formatted;
}

void TrimLineEnd(std::vector<ProjectedRun>* runs) {
  while (!runs->empty() && !runs->back().line_break) {
    std::string& text = runs->back().text;
    const std::size_t last = text.find_last_not_of(' ');
    text.erase(last == std::string::npos ? 0 : last + 1);
    if (!text.empty()) {
      return;
    }
    runs->pop_back();
  }
}

std::uint32_t VisibleBackground(const player::StyledTextRun& run) {
  constexpr std::uint32_t kAlphaShift = 24U;
  return run.has_background_color && (run.background_argb >> kAlphaShift) != 0
             ? run.background_argb
             : 0U;
}

void WriteHex(std::uint32_t value, std::ostream& output) {
  output << std::hex << std::setw(8) << std::setfill('0') << value << std::dec
         << std::setfill(' ');
}

std::string ProjectedEmphasis(const player::TextEmphasis& emphasis) {
  constexpr std::array<std::string_view, 4> kStyles = {"none", "auto", "filled",
                                                       "open"};
  constexpr std::array<std::string_view, 3> kSymbols = {"circle", "dot",
                                                        "sesame"};
  constexpr std::array<std::string_view, 3> kPositions = {"outside", "before",
                                                          "after"};
  if (emphasis.style == player::TextEmphasisStyle::kNone) {
    return {};
  }
  std::ostringstream projected;
  projected << kStyles.at(static_cast<std::size_t>(emphasis.style)) << ' '
            << kSymbols.at(static_cast<std::size_t>(emphasis.symbol)) << ' '
            << kPositions.at(static_cast<std::size_t>(emphasis.position));
  if (emphasis.has_color) {
    projected << ' ';
    WriteHex(emphasis.color_argb, projected);
  }
  return projected.str();
}

void WriteProjectedRun(const ProjectedRun& run, std::ostream& output) {
  constexpr std::uint32_t kOpaqueWhite = 0xFFFFFFFFU;
  if (run.line_break) {
    output << "break\n";
    return;
  }
  output << "text " << run.flags;
  if (run.colour != kOpaqueWhite) {
    output << ' ';
    WriteHex(run.colour, output);
  }
  if (run.background != 0U) {
    output << " bg ";
    WriteHex(run.background, output);
  }
  if (!run.size.empty()) {
    output << " size " << run.size;
  }
  if (!run.font.empty()) {
    output << " font " << std::quoted(run.font);
  }
  if (!run.emphasis.empty()) {
    output << " emphasis " << run.emphasis;
  }
  output << ' ' << std::quoted(run.text) << '\n';
}

void WriteRuns(const std::vector<player::StyledTextRun>& runs,
               const std::string& default_size, std::ostream& output) {
  constexpr std::uint32_t kOpaqueWhite = 0xFFFFFFFFU;
  constexpr std::string_view kDefaultFont =
      R"("Courier New", "Liberation Mono", "Courier", monospace)";
  std::vector<ProjectedRun> projected;
  for (const auto& run : runs) {
    if (run.text == "\n") {
      TrimLineEnd(&projected);
      projected.push_back({"", kOpaqueWhite, 0U, "", "", "", true, ""});
      continue;
    }
    const std::string flags{run.bold ? 'b' : '-', run.italic ? 'i' : '-',
                            run.underline ? 'u' : '-'};
    const auto colour =
        run.has_foreground_color ? run.foreground_argb : kOpaqueWhite;
    const std::uint32_t background = VisibleBackground(run);
    const std::string font =
        run.font_family == kDefaultFont ? std::string() : run.font_family;
    const std::string size = ProjectedSize(run, default_size);
    const std::string emphasis = ProjectedEmphasis(run.emphasis);
    if (!projected.empty() && !projected.back().line_break &&
        projected.back().flags == flags && projected.back().colour == colour &&
        projected.back().background == background &&
        projected.back().font == font && projected.back().size == size &&
        projected.back().emphasis == emphasis) {
      projected.back().text += run.text;
    } else {
      projected.push_back(
          {flags, colour, background, font, size, run.text, false, emphasis});
    }
  }
  TrimLineEnd(&projected);
  for (const auto& run : projected) {
    WriteProjectedRun(run, output);
  }
}

void WriteParagraph(const player::TextCue& cue, const std::string& default_size,
                    std::ostream& output) {
  output << "paragraph " << std::quoted(cue.region) << ' '
         << (cue.vertical ? 'v' : 'h') << ' '
         << (cue.right_to_left ? "rtl" : "ltr") << '\n';
  output << "align " << cue.alignment << '\n';
  if (cue.line_height > 0.0) {
    output << "line-height " << std::fixed << std::setprecision(6)
           << cue.line_height << '\n';
  }
  if (cue.shear_percent != 0.0) {
    output << "shear " << std::fixed << std::setprecision(6)
           << cue.shear_percent << '\n';
  }
  if (cue.has_region_background) {
    output << "region-background ";
    WriteHex(cue.region_background_argb, output);
    output << std::fixed << std::setprecision(6) << ' ' << cue.region_x_percent
           << ' ' << cue.region_y_percent << ' ' << cue.region_width_percent
           << ' ' << cue.region_height_percent << '\n';
  }
  if (!cue.snap_to_lines && (cue.position != 0.0 || cue.line != 0.0)) {
    const double x = cue.vertical ? cue.line : cue.position;
    const double y = cue.vertical ? cue.position : cue.line;
    output << "origin " << std::fixed << std::setprecision(6) << x << ' ' << y
           << '\n';
  }
  if (cue.line_alignment != "start") {
    output << "block " << cue.line_alignment << '\n';
  }
  if (cue.size != 100.0) {
    output << "inline-size " << std::fixed << std::setprecision(6) << cue.size
           << '\n';
  }
  WriteRuns(cue.runs, default_size, output);
}

std::string ProjectCues(const std::vector<player::TextCue>& cues,
                        const std::string& source) {
  const std::string default_size = DefaultFontSize(source);
  std::set<double> events{0.0};
  std::multimap<std::string_view, const player::TextCue*> ordered;
  for (const auto& cue : cues) {
    events.insert(cue.start_time);
    events.insert(cue.end_time);
    ordered.emplace(cue.region, &cue);
  }

  std::ostringstream timeline;
  timeline.imbue(std::locale::classic());
  timeline << std::fixed << std::setprecision(6);
  std::string previous;
  for (const double time : events) {
    std::ostringstream snapshot;
    snapshot.imbue(std::locale::classic());
    for (const auto& [region, cue] : ordered) {
      if (cue->start_time <= time && time < cue->end_time) {
        WriteParagraph(*cue, default_size, snapshot);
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

std::string ProjectImages(const std::vector<player::BitmapCue>& cues,
                          const std::map<std::string, std::string>& pixels) {
  std::set<double> events{0.0};
  for (const auto& cue : cues) {
    events.insert(cue.start_time);
    events.insert(cue.end_time);
  }

  std::ostringstream timeline;
  timeline.imbue(std::locale::classic());
  timeline << std::fixed << std::setprecision(6);
  std::vector<std::string> previous;
  for (const double time : events) {
    std::vector<std::string> active;
    for (const auto& cue : cues) {
      if (time < cue.start_time || time >= cue.end_time) {
        continue;
      }
      const std::string rgba(cue.rgba.begin(), cue.rgba.end());
      const auto image = std::ranges::find_if(
          pixels,
          [&rgba](const auto& fixture) { return fixture.second == rgba; });
      EXPECT_NE(image, pixels.end());
      EXPECT_TRUE(cue.has_region);
      std::ostringstream line;
      line.imbue(std::locale::classic());
      line << "image " << std::quoted(image == pixels.end() ? "" : image->first)
           << std::fixed << std::setprecision(6) << ' ' << cue.region_x_percent
           << ' ' << cue.region_y_percent << ' ' << cue.region_width_percent
           << ' ' << cue.region_height_percent << '\n';
      active.push_back(line.str());
    }
    std::ranges::sort(active);
    if (time == 0.0 || active != previous) {
      timeline << "at " << time << '\n';
      for (const auto& image : active) {
        timeline << image;
      }
      previous = std::move(active);
    }
  }
  return timeline.str();
}

struct ImageVector {
  std::string name;
  std::map<std::string, std::string> external;
};

class ImscImageIsdTest : public testing::TestWithParam<ImageVector> {};

TEST_P(ImscImageIsdTest, MatchesReferenceImageStructure) {
  const ImageVector& vector = GetParam();
  const std::string source = ReadFixture(vector.name + ".ttml");
  ASSERT_FALSE(source.empty()) << vector.name;
  const std::string reference = ReadFixture(vector.name + ".isd");
  ASSERT_FALSE(reference.empty()) << vector.name;
  const std::string embedded_pixels =
      ReadFixture("palette1.rgba", LUX_PNG_FIXTURE_DIR);
  ASSERT_FALSE(embedded_pixels.empty());
  TtmlParserOptions options;
  std::map<std::string, std::string> pixels{{"#embedded", embedded_pixels}};
  for (const auto& [reference_name, fixture] : vector.external) {
    const std::string png = ReadFixture(fixture + ".png", LUX_PNG_FIXTURE_DIR);
    const std::string rgba =
        ReadFixture(fixture + ".rgba", LUX_PNG_FIXTURE_DIR);
    ASSERT_FALSE(png.empty()) << fixture;
    ASSERT_FALSE(rgba.empty()) << fixture;
    options.images[reference_name] = png;
    pixels[reference_name] = rgba;
  }
  const auto parsed = ParseTtml(source, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_TRUE(parsed->text_cues.empty());
  EXPECT_EQ(ProjectImages(parsed->bitmap_cues, pixels), reference);
}

INSTANTIATE_TEST_SUITE_P(
    Imsc1, ImscImageIsdTest,
    testing::Values(
        ImageVector{"altText1", {{"altText1-img.png", "w3c_altText1"}}},
        ImageVector{"image-overlap", {{"altText1-img.png", "w3c_altText1"}}},
        ImageVector{"aspectRatio3",
                    {{"aspectRatio3-img.png", "w3c_aspectRatio3"}}},
        ImageVector{"aspectRatio4",
                    {{"aspectRatio4-img.png", "w3c_aspectRatio4"}}},
        ImageVector{"aspectRatio6",
                    {{"aspectRatio6-img.png", "w3c_aspectRatio6"}}},
        ImageVector{"displayAspectRatio003",
                    {{"displayAspectRatio003-img.png", "w3c_aspectRatio3"}}},
        ImageVector{"displayAspectRatio004",
                    {{"displayAspectRatio004-img.png", "w3c_aspectRatio4"}}},
        ImageVector{"image001", {{"image001-img.png", "w3c_image001"}}}),
    [](const testing::TestParamInfo<ImageVector>& info) {
      std::string name = info.param.name;
      std::ranges::replace(name, '-', '_');
      return name;
    });

class ImscIsdTest : public testing::TestWithParam<std::string> {};

TEST_P(ImscIsdTest, MatchesReferenceTextStructure) {
  const std::string source = ReadFixture(GetParam() + ".ttml");
  ASSERT_FALSE(source.empty()) << GetParam();
  const std::string reference = ReadFixture(GetParam() + ".isd");
  ASSERT_FALSE(reference.empty()) << GetParam();
  const auto parsed = ParseTtml(source);
  ASSERT_TRUE(parsed.ok()) << parsed.status();

  EXPECT_EQ(ProjectCues(parsed->text_cues, source), reference);
}

TEST(ImscCorpusTest, CellResolutionDeterminesTheEffectiveFontSize) {
  const std::map<std::string, double> cases = {
      {"cellresolution-001.ttml", 100.0 / 10.0},
      {"initial-value-cellresolution-001.ttml", 100.0 / 15.0},
  };
  for (const auto& [fixture, expected] : cases) {
    SCOPED_TRACE(fixture);
    const std::string source = ReadFixture(fixture);
    ASSERT_FALSE(source.empty());
    const auto parsed = ParseTtml(source);
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    ASSERT_EQ(parsed->text_cues.size(), 1U);
    EXPECT_DOUBLE_EQ(parsed->text_cues.front().font_size_basis_height, 100.0);
    ASSERT_FALSE(parsed->text_cues.front().runs.empty());
    for (const auto& run : parsed->text_cues.front().runs) {
      EXPECT_NEAR(run.font_size, expected, 0.000001);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    W3cImsc1, ImscIsdTest,
    testing::Values(
        "BasicTimeContainment001", "BasicTimeContainment002",
        "BasicTimeContainment003", "BasicTimeContainment004", "BasicTiming001",
        "BasicTiming002", "BasicTiming003", "BasicTiming005", "BasicTiming006",
        "BasicTiming007", "BasicTiming008", "BasicTiming010", "BeginDur001",
        "BeginEnd001", "BeginEnd003", "br-in-p-001", "br-in-span-001", "Br001",
        "Color001", "Color002", "Color003", "Color004", "Color005", "Color007",
        "Color008", "Color009", "content-in-multiple-div-001",
        "cumulative-rows-001", "cumulative-rows-002", "cumulative-words-001",
        "cumulative-words-002", "Direction001", "Direction002", "Direction003",
        "Direction004", "Direction005", "Direction006", "Display001",
        "Display002", "Display004", "DisplayAlign001", "DisplayAlign002",
        "DisplayAlign003", "DisplayAlign004", "displayalign-after-001",
        "displayalign-before-001", "displayalign-center-001", "Div001",
        "Div002", "Div003", "DocumentExample120", "DocumentExample822",
        "DocumentExample823", "DocumentExample824", "Extent001", "Extent002",
        "font-style-normal-001", "FontFamily001", "FontFamily002",
        "FontFamily003", "FontFamily004", "FontFamily005", "FontFamily006",
        "FontFamily007", "FontFamily008", "FontFamily009", "BackgroundColor001",
        "BackgroundColor002", "BackgroundColor003", "BackgroundColor004",
        "BackgroundColor005", "BackgroundColor006", "BackgroundColor007",
        "BackgroundColor008", "BackgroundColor009", "BackgroundColor010",
        "backgroundColor-region-p-span-001",
        "backgroundColor-region-p-span-002", "backgroundcolor-rgba-001",
        "font-weight-001", "font-weight-normal-001", "FontStyle001",
        "FontStyle002", "FontStyle003", "FontWeight001", "FontWeight002",
        "four-active-regions-001", "idrefs-style-001", "MediaParTiming001",
        "MediaParTiming003", "MediaSeqTiming001", "MediaSeqTiming002",
        "MediaSeqTiming003", "MediaSeqTiming004", "MediaSeqTiming005",
        "MediaSeqTiming006", "mutiple-regions-sequence-001", "Opacity001",
        "Opacity002", "Opacity003", "Opacity004", "Origin001", "Origin002",
        "Padding001", "Padding002", "Padding003", "Padding004", "Padding007",
        "padding-one-value-001", "padding-two-values-001",
        "padding-three-values-001", "padding-four-values-001", "Paragraph001",
        "Paragraph003", "Paragraph004", "Paragraph005", "region-run-style",
        "region-timing", "space-preserve-001", "Span001", "Span002", "Span003",
        "Span004", "Span005", "special-character-001", "Structure001",
        "Structure002", "Style001", "styleInheritance-001", "Styling001",
        "text-decoration-none-001", "textalign-center-001", "textalign-end-001",
        "textalign-left-001", "textalign-right-001", "textalign-start-001",
        "TextAlign001", "TextAlign002", "TextAlign003", "TextAlign004",
        "TextAlign005", "TextAlign006", "TextDecoration001",
        "TextDecoration002", "TextDecoration003", "TextDecoration004",
        "TextDecoration005", "TextDecoration006", "TextDecoration007",
        "TextDecoration008", "TextDecoration009", "TextDecoration010",
        "TextDecoration011", "TextDecoration012", "TextDecoration013",
        "TimeExpressions001", "timing-on-span-001", "timing-on-span-002",
        "Tt001", "Tt002", "Tt003", "Visibility001", "Visibility002",
        "Visibility003", "region-visibility", "FontSize001", "FontSize002",
        "FontSize004", "fontsize-001", "font-size-cells", "font-size-body",
        "writing-mode-lr-001", "writing-mode-lrtb-001", "writing-mode-rl-001",
        "writing-mode-rltb-001", "writing-mode-tb-001", "writing-mode-tbrl-001",
        "WritingMode001", "WritingMode002", "WritingMode003", "WritingMode004",
        "WritingMode005", "WritingMode006", "WritingMode007", "WritingMode008",
        "WritingMode009", "WritingMode010", "ShowBackground002",
        "LineHeight001", "LineHeight002", "LineHeight003", "LineHeight006",
        "lineheight-001", "aspectRatio1", "aspectRatio2", "aspectRatio5",
        "cellresolution-001", "initial-value-cellresolution-001",
        "foreign-namespace-in-header-001", "region-extent", "Foreign001",
        "foreign-namespace-in-p-001", "initial001", "initial002",
        "lengthRootContainerRelative001", "lengthRootContainerRelative002",
        "lengthRootContainerRelative003", "lengthRootContainerRelative004",
        "position001", "position002", "shear001", "shear002", "shear003",
        "textEmphasis001", "textEmphasis002", "textEmphasis003",
        "textEmphasis004"),
    [](const testing::TestParamInfo<std::string>& info) {
      std::string name = info.param;
      std::ranges::replace(name, '-', '_');
      return name;
    });

TEST(ImscCorpusTest, CrossAxisPositionOffsetsKeepTheResolvableAxis) {
  const std::string source = ReadFixture("position003.ttml");
  ASSERT_FALSE(source.empty());
  std::string expected = ReadFixture("position003.isd");
  const auto replace_region = [&expected](const std::string& region,
                                          const std::string& imscjs,
                                          const std::string& resolved) {
    const std::string head =
        "paragraph \"" + region + "\" h ltr\nalign center\n";
    const std::size_t found = expected.find(head + imscjs);
    ASSERT_NE(found, std::string::npos) << region;
    expected.replace(found + head.size(), imscjs.size(), resolved);
  };
  replace_region("r6",
                 "region-background ff000000 25.000000 40.000000 60.000000 "
                 "20.000000\norigin 25.000000 50.000000\n",
                 "region-background ff000000 0.000000 40.000000 60.000000 "
                 "20.000000\norigin 0.000000 50.000000\n");
  replace_region("r19",
                 "region-background ff000000 0.000000 25.000000 60.000000 "
                 "20.000000\norigin 0.000000 35.000000\n",
                 "region-background ff000000 0.000000 0.000000 60.000000 "
                 "20.000000\norigin 0.000000 10.000000\n");
  replace_region("r23",
                 "region-background ff000000 40.000000 25.000000 60.000000 "
                 "20.000000\norigin 40.000000 35.000000\n",
                 "region-background ff000000 40.000000 0.000000 60.000000 "
                 "20.000000\norigin 40.000000 10.000000\n");
  const auto parsed = ParseTtml(source);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(ProjectCues(parsed->text_cues, source), expected);
}

constexpr double kOpenEnd = 3600.0;

class ImscOpenEndIsdTest : public testing::TestWithParam<std::string> {};

TEST_P(ImscOpenEndIsdTest, MatchesReferenceUntilTheImplicitEnd) {
  const std::string source = ReadFixture(GetParam() + ".ttml");
  ASSERT_FALSE(source.empty()) << GetParam();
  const std::string reference = ReadFixture(GetParam() + ".isd");
  ASSERT_FALSE(reference.empty()) << GetParam();
  TtmlParserOptions options;
  options.implicit_end = kOpenEnd;
  const auto parsed = ParseTtml(source, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();

  std::string projected = ProjectCues(parsed->text_cues, source);
  const std::string closing = "at 3600.000000\n";
  ASSERT_TRUE(projected.ends_with(closing)) << projected;
  projected.resize(projected.size() - closing.size());
  EXPECT_EQ(projected, reference);
}

TEST_P(ImscOpenEndIsdTest, IsRejectedWithoutAnImplicitEnd) {
  const std::string source = ReadFixture(GetParam() + ".ttml");
  ASSERT_FALSE(source.empty()) << GetParam();
  EXPECT_FALSE(ParseTtml(source).ok());
}

INSTANTIATE_TEST_SUITE_P(W3cImsc1OpenEnd, ImscOpenEndIsdTest,
                         testing::Values("BasicTiming011", "BasicTiming012",
                                         "BeginEnd002", "FixedBeginEnd002",
                                         "Paragraph002", "nested-region-001",
                                         "unicode-non-bmp-character"),
                         [](const testing::TestParamInfo<std::string>& info) {
                           std::string name = info.param;
                           std::ranges::replace(name, '-', '_');
                           return name;
                         });

}
}
