#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "corpus_support.h"
#include "font_test_support.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "penumbra/interface/crypto_provider.h"
#include "subset_font_support.h"
#include "theme_tool.h"
#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/theme_files.h"
#include "woff2_encoder.h"

namespace lux::theme_tool {
namespace {

namespace theme = umbra::theme;
namespace base = umbra::base;
using subset_testing::SubsetFontSpec;
using theme::corpus_testing::CorpusCase;
using theme::corpus_testing::LoadCorpus;
using theme::corpus_testing::Materialise;
using theme::font_testing::FontSpec;
using theme::font_testing::TrueTypeFont;
using theme::manifest_testing::Edit;
using theme::manifest_testing::FilesFor;
using theme::manifest_testing::Parse;
using theme::manifest_testing::ReadText;
using theme::manifest_testing::Serialise;

std::string Quote(const std::string& hex) { return "\"" + hex + "\""; }

std::map<std::string, std::string> PassingColours() {
  return {{"color.surface.base", Quote("#101010")},
          {"color.surface.elevated", Quote("#1c1c1c")},
          {"color.text.primary", Quote("#ffffff")},
          {"color.text.secondary", Quote("#d0d0d0")},
          {"color.control.background", Quote("#202020")},
          {"color.control.foreground", Quote("#ffffff")},
          {"color.control.hover", Quote("#303030")},
          {"color.control.pressed", Quote("#101010")},
          {"color.control.disabled", Quote("#404040")},
          {"color.text.disabled", Quote("#808080")},
          {"color.focus.ring", Quote("#80c0ff")}};
}

std::map<std::string, std::string> ContrastWarningColours() {
  std::map<std::string, std::string> colours = PassingColours();
  colours["color.surface.base"] = Quote("#000000");
  colours["color.surface.elevated"] = Quote("#000000");
  colours["color.text.primary"] = Quote("#767676");
  colours["color.text.secondary"] = Quote("#969696");
  colours["color.focus.ring"] = Quote("#5b5b5b");
  return colours;
}

struct Outcome {
  int status = 0;
  std::string out;
  std::string err;
};

class ThemeToolTest : public testing::Test {
 protected:
  void SetUp() override {
    static std::atomic<int> counter{0};
    root_ = std::filesystem::temp_directory_path() /
            absl::StrCat(
                "lux-theme-tool-",
                std::chrono::steady_clock::now().time_since_epoch().count(),
                "-", counter++);
    std::filesystem::remove_all(root_);
    std::filesystem::create_directories(root_);
    manifest_ = Parse(
        ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/harbour.theme.json")));
    Edit(manifest_, "remove", "/$schema", base::JsonValue{});
    const theme::Contract& contract = theme::EmbeddedContract();
    for (std::string name : contract.replaceable_icons) {
      if (contract.icon_introduction.contains(name)) {
        continue;
      }
      const std::string member = "/icons/" + name;
      std::ranges::replace(name, '_', '-');
      Edit(manifest_, "set", member,
           base::JsonValue{absl::StrCat("icons/", name, ".svg")});
    }
    Edit(manifest_, "set", "/options/dock/tokens",
         Parse(R"({"bare":["tokens/dock-bare.tokens.json"]})"));
  }

  void TearDown() override { std::filesystem::remove_all(root_); }

  [[nodiscard]] theme::ThemeFiles Files(
      const std::map<std::string, std::string>& colours) const {
    theme::ThemeFiles files =
        FilesFor(Serialise(manifest_), theme::EmbeddedContract(), colours);
    files["fonts/example-sans-variable.woff2"] = Woff2(FontSpec{});
    return files;
  }

  [[nodiscard]] static std::string Woff2(const FontSpec& spec) {
    return EncodeWoff2(TrueTypeFont(spec)).value_or("");
  }

  [[nodiscard]] std::filesystem::path Folder(
      const std::string& name, const theme::ThemeFiles& files) const {
    const std::filesystem::path folder = root_ / name;
    for (const auto& [path, content] : files) {
      const std::filesystem::path target = folder / path;
      std::filesystem::create_directories(target.parent_path());
      std::ofstream(target, std::ios::binary) << content;
    }
    return folder;
  }

  [[nodiscard]] std::filesystem::path Valid(const std::string& name) const {
    return Folder(name, Files(PassingColours()));
  }

  Outcome Run(std::vector<std::string> arguments) {
    std::vector<std::string_view> views(arguments.begin(), arguments.end());
    std::ostringstream out;
    std::ostringstream err;
    Outcome outcome;
    outcome.status = lux::theme_tool::Run(
        views, Environment{.out = &out, .err = &err, .crypto = &crypto_});
    outcome.out = out.str();
    outcome.err = err.str();
    return outcome;
  }

  static std::string ReadBytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream),
            std::istreambuf_iterator<char>()};
  }

  std::filesystem::path root_;
  base::JsonValue manifest_;
  penumbra::desktop::OpenSslCryptoProvider crypto_;
};

constexpr std::string_view kLoadingLottie =
    R"({"fr":60,"ip":0,"op":72,"w":24,"h":24,"assets":[],"layers":[
{"ty":4,"nm":"icon","ip":0,"op":72,"ks":{"r":{"a":1,"k":[
{"t":0,"s":[0],"i":{"x":[1],"y":[1]},"o":{"x":[0],"y":[0]}},{"t":72,"s":[360]}]}},"shapes":[]},
{"ty":4,"nm":"arc","ip":0,"op":72,"ks":{},"shapes":[{"ty":"gr","it":[
{"ty":"sh","nm":"arc","ks":{"a":0,"k":{"i":[[0,0],[0,0]],"o":[[0,0],[0,0]],"v":[[2,2],[20,20]],"c":false}}},
{"ty":"st","c":{"a":1,"k":[
{"t":0,"s":[1,0,0,1],"i":{"x":[1],"y":[1]},"o":{"x":[0],"y":[0]}},
{"t":36,"s":[0,0,1,1],"i":{"x":[1],"y":[1]},"o":{"x":[0],"y":[0]}},
{"t":72,"s":[1,0,0,1]}]},"w":{"a":0,"k":2},"o":{"a":0,"k":100}},
{"ty":"tm","s":{"a":0,"k":0},"e":{"a":1,"k":[
{"t":0,"s":[10],"i":{"x":[0.5],"y":[1]},"o":{"x":[0.5],"y":[0]}},
{"t":36,"s":[75],"i":{"x":[0.5],"y":[1]},"o":{"x":[0.5],"y":[0]}},
{"t":72,"s":[10]}]},"o":{"a":0,"k":0}}]}]}]})";

constexpr std::string_view kGlyphIcon =
    R"(<svg viewBox="0 0 24 24"><path id="glyph" d="M 6 4 L 20 12 L 20 13 L 6 20 L 6 4 Z"/></svg>)";

std::string PlayPauseLottie() {
  return ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/lottie/play-pause.json"));
}

struct Rejection {
  std::string name;
  std::string operation;
  std::string pointer;
  std::string value;
  std::string rule;
  std::string phrase;
};

TEST_F(ThemeToolTest, CheckAcceptsAThemeFolder) {
  const Outcome outcome = Run({"check", Valid("good").string()});
  EXPECT_EQ(outcome.status, kExitOk) << outcome.err;
  EXPECT_NE(outcome.out.find("accepted with 0 warnings"), std::string::npos)
      << outcome.out;
}

TEST_F(ThemeToolTest, CheckRejectsAFontTheSanitiserRefuses) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] = "not a font";
  const Outcome outcome = Run({"check", Folder("badfont", files).string()});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("theme.font.format"), std::string::npos)
      << outcome.err;
}

TEST_F(ThemeToolTest, CheckAcceptsAHintedFontBecausePackStripsIt) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] =
      Woff2(FontSpec{.glyphs = 3,
                     .hinting_tables = true,
                     .glyph_instructions = true,
                     .composite_instructions = true});
  const Outcome outcome = Run({"check", Folder("hinted", files).string()});
  EXPECT_EQ(outcome.status, kExitOk) << outcome.err;
}

TEST_F(ThemeToolTest,
       PackStoresTheRewrittenFontAndABundleCheckHoldsItToRuntimeRules) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] =
      Woff2(FontSpec{.glyphs = 3,
                     .hinting_tables = true,
                     .glyph_instructions = true,
                     .composite_instructions = true});
  const std::string output = (root_ / "font.lux").string();
  const Outcome packed =
      Run({"pack", Folder("fontpack", files).string(), "-o", output});
  ASSERT_EQ(packed.status, kExitOk) << packed.err;
  std::vector<theme::Diagnostic> diagnostics;
  const auto unpacked = theme::UnpackBundle(ReadBytes(output), diagnostics);
  ASSERT_TRUE(unpacked.has_value());
  const std::string& stored = unpacked->at("fonts/example-sans-variable.woff2");
  EXPECT_EQ(stored.substr(0, 4), "wOF2");
  EXPECT_NE(stored, files.at("fonts/example-sans-variable.woff2"));
  EXPECT_EQ(Run({"check", output}).status, kExitOk);
}

TEST_F(ThemeToolTest, CompileKeepsTheRewrittenFontsInTheCompiledTheme) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] =
      Woff2(FontSpec{.glyphs = 3,
                     .hinting_tables = true,
                     .glyph_instructions = true,
                     .composite_instructions = true});
  const std::string output = (root_ / "font.luxc").string();
  const Outcome compiled =
      Run({"compile", Folder("fontcompile", files).string(), "-o", output});
  ASSERT_EQ(compiled.status, kExitOk) << compiled.err;
  const std::string data = ReadBytes(output);
  const std::optional<theme::CompiledTheme> read = theme::ReadCompiledTheme(
      {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()});
  ASSERT_TRUE(read.has_value());
  EXPECT_TRUE(absl::StrContains(read->fonts, R"("family":"Example Sans")"))
      << read->fonts;
  EXPECT_TRUE(absl::StrContains(read->fonts, R"("weight":[400,700])"));

  const std::string bundle = (root_ / "font.lux").string();
  ASSERT_EQ(
      Run({"pack", (root_ / "fontcompile").string(), "-o", bundle}).status,
      kExitOk);
  std::vector<theme::Diagnostic> diagnostics;
  const auto packed = theme::UnpackBundle(ReadBytes(bundle), diagnostics);
  ASSERT_TRUE(packed.has_value());
  const std::string& stored = packed->at("fonts/example-sans-variable.woff2");
  EXPECT_NE(stored, files.at("fonts/example-sans-variable.woff2"));
  EXPECT_TRUE(absl::StrContains(
      read->fonts,
      absl::StrCat(R"("data":")", absl::Base64Escape(stored), "\"")));
}

TEST_F(ThemeToolTest, CompileRefusesAFontTheSanitiserRefuses) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] = "not a font";
  const std::string output = (root_ / "bad.luxc").string();
  const Outcome outcome =
      Run({"compile", Folder("badcompile", files).string(), "-o", output});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("theme.font.format"), std::string::npos)
      << outcome.err;
  EXPECT_FALSE(std::filesystem::exists(output));
}

std::string SubsetFace(const SubsetFontSpec& spec) {
  return EncodeWoff2(subset_testing::SubsetFont(spec)).value_or("");
}

std::string RuntimeSfnt(const std::string& stored) {
  const std::unique_ptr<theme::FontSanitiser> sanitiser =
      theme::CreateOpenTypeSanitiser();
  return sanitiser->Sanitise(stored, theme::FontMode::kRuntime).bytes;
}

TEST_F(ThemeToolTest, PackSubsetsTheFaceToTheDeclaredRangesAndKeepsTnum) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] = SubsetFace(SubsetFontSpec{});
  const std::string output = (root_ / "subset.luxtheme").string();
  const Outcome packed =
      Run({"pack", Folder("subsetpack", files).string(), "-o", output});
  ASSERT_EQ(packed.status, kExitOk) << packed.err;
  std::vector<theme::Diagnostic> diagnostics;
  const auto unpacked = theme::UnpackBundle(ReadBytes(output), diagnostics);
  ASSERT_TRUE(unpacked.has_value());
  const subset_testing::OpenFont stored(
      RuntimeSfnt(unpacked->at("fonts/example-sans-variable.woff2")));
  EXPECT_EQ(stored.Unicodes(), (std::set<std::uint32_t>{0x41, 0x42, 0xE9}));
  EXPECT_EQ(stored.Features(), (std::set<std::string>{"tnum"}));
  EXPECT_EQ(Run({"check", output}).status, kExitOk);
}

TEST_F(ThemeToolTest, PackingTwiceGivesByteIdenticalSubsetFonts) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] = SubsetFace(SubsetFontSpec{});
  const std::string folder = Folder("subsettwice", files).string();
  const std::string first = (root_ / "one.luxtheme").string();
  const std::string second = (root_ / "two.luxtheme").string();
  ASSERT_EQ(Run({"pack", folder, "-o", first}).status, kExitOk);
  ASSERT_EQ(Run({"pack", folder, "-o", second}).status, kExitOk);
  EXPECT_FALSE(ReadBytes(first).empty());
  EXPECT_EQ(ReadBytes(first), ReadBytes(second));
}

TEST_F(ThemeToolTest, PackReportsAReservedFontNameTheSubsetStillCarries) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] = SubsetFace(SubsetFontSpec{
      .copyright = "Copyright 2026. With Reserved Font Name \"Example Sans\".",
      .family = "Example Sans",
      .padding_glyphs = 0,
      .padding_points = 0});
  const std::string folder = Folder("reserved", files).string();
  const std::string output = (root_ / "reserved.luxtheme").string();
  const Outcome loose = Run({"pack", folder, "-o", output});
  EXPECT_EQ(loose.status, kExitOk) << loose.err;
  EXPECT_NE(loose.err.find("warning [theme.font.reserved_name]"),
            std::string::npos)
      << loose.err;
  EXPECT_NE(loose.err.find("Example Sans"), std::string::npos) << loose.err;
  const Outcome strict = Run(
      {"pack", "--strict", folder, "-o", (root_ / "strict.luxtheme").string()});
  EXPECT_EQ(strict.status, kExitRejected);
}

TEST_F(ThemeToolTest, PackIgnoresAReservedNameTheFontNoLongerUses) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] = SubsetFace(SubsetFontSpec{
      .copyright = "Copyright 2026. With Reserved Font Name \"Example Sans\".",
      .family = "Lux Sans",
      .padding_glyphs = 0,
      .padding_points = 0});
  const Outcome outcome =
      Run({"pack", "--strict", Folder("renamed", files).string(), "-o",
           (root_ / "renamed.luxtheme").string()});
  EXPECT_EQ(outcome.status, kExitOk) << outcome.err;
  EXPECT_EQ(outcome.err.find("theme.font.reserved_name"), std::string::npos);
}

TEST_F(ThemeToolTest, StrictCheckRejectsFontsOverTheOfficialBudget) {
  Edit(manifest_, "set", "/fonts/text/faces/0/file",
       base::JsonValue{"fonts/example-sans.ttf"});
  Edit(manifest_, "set", "/fonts/text/unicodeRanges",
       Parse(R"(["U+0020-007E","U+1000-1FFF"])"));
  theme::ThemeFiles files = Files(PassingColours());
  files.erase("fonts/example-sans-variable.woff2");
  files["fonts/example-sans.ttf"] =
      subset_testing::SubsetFont(SubsetFontSpec{.copyright = "Copyright 2026",
                                                .family = "Example Sans",
                                                .padding_glyphs = 600,
                                                .padding_points = 60});
  ASSERT_LE(files.at("fonts/example-sans.ttf").size(),
            theme::kMaxFontFaceBytes);
  const std::string folder = Folder("heavy", files).string();
  EXPECT_EQ(Run({"check", folder}).status, kExitOk);
  const Outcome strict = Run({"check", "--strict", folder});
  EXPECT_EQ(strict.status, kExitRejected);
  EXPECT_NE(strict.err.find("theme.limit.fonts.official"), std::string::npos)
      << strict.err;
}

TEST_F(ThemeToolTest, PackingShrinksHeavyFontsBelowTheOfficialBudget) {
  Edit(manifest_, "set", "/fonts/text/faces/0/file",
       base::JsonValue{"fonts/example-sans.ttf"});
  theme::ThemeFiles files = Files(PassingColours());
  files.erase("fonts/example-sans-variable.woff2");
  files["fonts/example-sans.ttf"] =
      subset_testing::SubsetFont(SubsetFontSpec{.copyright = "Copyright 2026",
                                                .family = "Example Sans",
                                                .padding_glyphs = 600,
                                                .padding_points = 60});
  const Outcome packed =
      Run({"pack", "--strict", Folder("heavypack", files).string(), "-o",
           (root_ / "heavy.luxtheme").string()});
  EXPECT_EQ(packed.status, kExitOk) << packed.err;
}

TEST_F(ThemeToolTest, CheckingABundleWithAHintedFontRejectsIt) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] =
      Woff2(FontSpec{.glyphs = 2,
                     .hinting_tables = true,
                     .glyph_instructions = false,
                     .composite_instructions = false});
  const std::string folder = Folder("handmade", files).string();
  std::vector<theme::Diagnostic> diagnostics;
  const auto read = theme::PackBundle(files, diagnostics);
  ASSERT_TRUE(read.has_value());
  const std::string bundle = (root_ / "handmade.lux").string();
  std::ofstream(bundle, std::ios::binary) << *read;
  const Outcome outcome = Run({"check", bundle});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("theme.font.hinting"), std::string::npos)
      << outcome.err;
  EXPECT_EQ(Run({"check", folder}).status, kExitOk);
}

TEST_F(ThemeToolTest, PackRefusesAFontOverTheLimitsAndWritesNothing) {
  theme::ThemeFiles files = Files(PassingColours());
  files["fonts/example-sans-variable.woff2"] =
      Woff2(FontSpec{.glyphs = theme::kMaxFontGlyphs + 1});
  const std::string output = (root_ / "never-font.lux").string();
  const Outcome outcome =
      Run({"pack", Folder("glyphs", files).string(), "-o", output});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("theme.font.glyphs"), std::string::npos)
      << outcome.err;
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, CheckRejectsABrokenThemeWithDiagnostics) {
  Edit(manifest_, "remove", "/id", base::JsonValue{});
  const Outcome outcome =
      Run({"check", Folder("broken", Files(PassingColours())).string()});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("error [theme."), std::string::npos)
      << outcome.err;
  EXPECT_NE(outcome.err.find("is rejected"), std::string::npos) << outcome.err;
}

TEST_F(ThemeToolTest, CheckRejectsAThemeWhoseContrastFails) {
  std::map<std::string, std::string> colours = PassingColours();
  colours["color.text.primary"] = Quote("#202020");
  const Outcome outcome =
      Run({"check", Folder("dim", Files(colours)).string()});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("[theme.contrast.error]"), std::string::npos)
      << outcome.err;
}

TEST_F(ThemeToolTest, MissingIconsWarnAndStrictRejectsThem) {
  Edit(manifest_, "remove", "/icons/play", base::JsonValue{});
  const std::string folder = Folder("icons", Files(PassingColours())).string();
  const Outcome relaxed = Run({"check", folder});
  EXPECT_EQ(relaxed.status, kExitOk) << relaxed.err;
  EXPECT_NE(relaxed.err.find("warning [theme.icon.omitted]"), std::string::npos)
      << relaxed.err;
  const Outcome strict = Run({"check", "--strict", folder});
  EXPECT_EQ(strict.status, kExitRejected);
  EXPECT_NE(strict.err.find("error [theme.icon.omitted]"), std::string::npos)
      << strict.err;
}

TEST_F(ThemeToolTest, StrictNamesEachInvalidContractTwoMember) {
  Edit(manifest_, "set", "/requires/contract", Parse("2"));
  const theme::Contract& contract = theme::EmbeddedContract();
  for (const auto& [icon, version] : contract.icon_introduction) {
    if (version == 2) {
      Edit(manifest_, "set", "/icons/" + icon, Parse(R"("icons/play.svg")"));
    }
  }
  Edit(manifest_, "set", "/statistics", Parse("{}"));
  const base::JsonValue valid = manifest_;
  EXPECT_EQ(Run({"check", "--strict", Valid("valid").string()}).status,
            kExitOk);

  std::map<std::string, std::pair<std::string, std::string>> cases = {
      {"/settingsMenu", {R"("grid")", "theme.menu.style"}},
      {"/statistics/surface", {R"("glassless")", "theme.statistics"}},
      {"/statistics/inSettings", {"0", "theme.statistics"}},
      {"/detailed", {"0", "theme.detailed"}},
      {"/reconnecting", {R"("drawer")", "theme.reconnecting"}},
      {"/settings/ui.controls.skip_feedback",
       {R"("seconds")", "theme.settings.value"}},
  };
  for (std::string_view slot : {"open", "page", "choice", "close"}) {
    cases.emplace(absl::StrCat("/animations/menu.", slot),
                  std::pair{"true", "theme.animation.type"});
  }
  for (const auto& [icon, version] : contract.icon_introduction) {
    if (version == 2) {
      cases.emplace("/icons/" + icon,
                    std::pair{"false", "theme.file.reference"});
    }
  }
  for (const auto& [member, expected] : cases) {
    SCOPED_TRACE(member);
    const auto& [value, rule] = expected;
    manifest_ = valid;
    Edit(manifest_, "set", member, Parse(value));
    const Outcome outcome =
        Run({"check", "--strict", Valid("invalid").string()});
    EXPECT_EQ(outcome.status, kExitRejected) << outcome.err;
    EXPECT_NE(outcome.err.find(
                  absl::StrCat("error [", rule, "] theme.json ", member, ":")),
              std::string::npos)
        << outcome.err;
  }
}

TEST_F(ThemeToolTest, StrictAcceptsAContrastWarning) {
  const std::string folder =
      Folder("warn", Files(ContrastWarningColours())).string();
  const Outcome strict = Run({"check", "--strict", folder});
  EXPECT_EQ(strict.status, kExitOk) << strict.err;
  EXPECT_NE(strict.err.find("warning [theme.contrast.warning]"),
            std::string::npos)
      << strict.err;
  EXPECT_EQ(strict.err.find("error"), std::string::npos) << strict.err;
}

TEST_F(ThemeToolTest, CompileReportsAWarningOnlyAnOptionRaisesOnce) {
  Edit(manifest_, "set", "/options/dim",
       Parse(R"({"values":["off","on"],"default":"off",
                 "tokens":{"on":["tokens/dim.tokens.json"]}})"));
  std::map<std::string, std::string> colours = PassingColours();
  colours["color.surface.base"] = Quote("#000000");
  colours["color.surface.elevated"] = Quote("#000000");
  theme::ThemeFiles files = Files(colours);
  files["tokens/dim.tokens.json"] =
      R"({"color":{"text":{"primary":{"$type":"color","$value":"#767676"}}}})";
  const std::string folder = Folder("dimmed", files).string();
  const std::string_view warning = "warning [theme.contrast.warning]";
  const Outcome checked = Run({"check", folder});
  ASSERT_EQ(checked.status, kExitOk) << checked.err;
  EXPECT_EQ(checked.err.find(warning), std::string::npos) << checked.err;
  const Outcome compiled =
      Run({"compile", "--strict", folder, "-o", (root_ / "dim.luxc").string()});
  EXPECT_EQ(compiled.status, kExitOk) << compiled.err;
  const size_t first = compiled.err.find(warning);
  ASSERT_NE(first, std::string::npos) << compiled.err;
  const std::string line =
      compiled.err.substr(first, compiled.err.find('\n', first) - first);
  EXPECT_EQ(compiled.err.find(line, first + line.size()), std::string::npos)
      << compiled.err;
}

TEST_F(ThemeToolTest, PackIsByteIdenticalAcrossRunsAndPrintsTheDigest) {
  const std::string folder = Valid("pack").string();
  const std::string first = (root_ / "first.lux").string();
  const std::string second = (root_ / "second.lux").string();
  const Outcome one = Run({"pack", folder, "-o", first});
  const Outcome two = Run({"pack", "--output", second, folder});
  ASSERT_EQ(one.status, kExitOk) << one.err;
  ASSERT_EQ(two.status, kExitOk) << two.err;
  const std::string bytes = ReadBytes(first);
  ASSERT_FALSE(bytes.empty());
  EXPECT_EQ(bytes, ReadBytes(second));
  const penumbra::CryptoResult hash = crypto_.ComputeHash(
      penumbra::HashAlgorithm::kSha256,
      std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()),
                bytes.size()));
  ASSERT_TRUE(hash.ok);
  const std::string expected = absl::BytesToHexString(std::string_view(
      reinterpret_cast<const char*>(hash.bytes.data()), hash.bytes.size()));
  EXPECT_EQ(one.out, absl::StrCat("sha256:", expected, "  ", first, "\n"));
  EXPECT_EQ(one.out.substr(0, one.out.find("  ")),
            two.out.substr(0, two.out.find("  ")));
}

TEST_F(ThemeToolTest, PackWritesTheCanonicalBundleWithNormalisedSvg) {
  theme::ThemeFiles files = Files(PassingColours());
  files["icons/play.svg"] =
      R"(<svg viewBox="0 0 24 24"><rect x="1" y="1" width="2" height="2"/></svg>)";
  const std::string output = (root_ / "play.lux").string();
  const Outcome outcome =
      Run({"pack", Folder("svg", files).string(), "-o", output});
  ASSERT_EQ(outcome.status, kExitOk) << outcome.err;
  std::vector<theme::Diagnostic> diagnostics;
  const auto unpacked = theme::UnpackBundle(ReadBytes(output), diagnostics);
  ASSERT_TRUE(unpacked.has_value());
  EXPECT_TRUE(diagnostics.empty());
  EXPECT_EQ(
      unpacked->at("icons/play.svg"),
      R"(<svg viewBox="0 0 24 24"><path d="M1 1 L3 1 L3 3 L1 3 Z"/></svg>)");
}

TEST_F(ThemeToolTest, PackNamesTheBundleAfterTheThemeWhenGivenNoOutput) {
  const std::filesystem::path previous = std::filesystem::current_path();
  std::filesystem::current_path(root_);
  const Outcome outcome = Run({"pack", Valid("named").string()});
  std::filesystem::current_path(previous);
  ASSERT_EQ(outcome.status, kExitOk) << outcome.err;
  EXPECT_TRUE(
      std::filesystem::exists(root_ / "cat.lux.theme.harbour-0.1.0.lux"));
}

TEST_F(ThemeToolTest, CheckingAPackedBundleGivesTheFolderDiagnostics) {
  Edit(manifest_, "remove", "/icons/play", base::JsonValue{});
  const std::string folder =
      Folder("both", Files(ContrastWarningColours())).string();
  const std::string bundle = (root_ / "both.lux").string();
  ASSERT_EQ(Run({"pack", folder, "-o", bundle}).status, kExitOk);
  const Outcome from_folder = Run({"check", folder});
  const Outcome from_bundle = Run({"check", bundle});
  EXPECT_EQ(from_folder.status, kExitOk);
  EXPECT_EQ(from_bundle.status, kExitOk);
  EXPECT_FALSE(from_folder.err.empty());
  EXPECT_EQ(from_folder.err, from_bundle.err);
}

TEST_F(ThemeToolTest, PackRefusesARejectedThemeAndWritesNothing) {
  Edit(manifest_, "remove", "/id", base::JsonValue{});
  const std::string output = (root_ / "never.lux").string();
  const Outcome outcome = Run(
      {"pack", Folder("bad", Files(PassingColours())).string(), "-o", output});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, StrictPackRefusesAWarningTheLooseCheckAllows) {
  Edit(manifest_, "remove", "/icons/play", base::JsonValue{});
  const std::string folder = Folder("loose", Files(PassingColours())).string();
  const std::string output = (root_ / "loose.lux").string();
  EXPECT_EQ(Run({"pack", "--strict", folder, "-o", output}).status,
            kExitRejected);
  EXPECT_FALSE(std::filesystem::exists(output));
  EXPECT_EQ(Run({"pack", folder, "-o", output}).status, kExitOk);
  EXPECT_TRUE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, PackTakesAFolderNotABundle) {
  const std::string bundle = (root_ / "in.lux").string();
  ASSERT_EQ(Run({"pack", Valid("source").string(), "-o", bundle}).status,
            kExitOk);
  const Outcome outcome = Run({"pack", bundle, "-o", (root_ / "out").string()});
  EXPECT_EQ(outcome.status, kExitUsage);
  EXPECT_FALSE(std::filesystem::exists(root_ / "out"));
}

TEST_F(ThemeToolTest, CompileWritesTheSameDataForAFolderAndItsBundle) {
  const std::string folder = Valid("compile").string();
  const std::string bundle = (root_ / "compile.lux").string();
  const std::string first = (root_ / "folder.luxc").string();
  const std::string second = (root_ / "bundle.luxc").string();
  ASSERT_EQ(Run({"pack", folder, "-o", bundle}).status, kExitOk);
  const Outcome from_folder = Run({"compile", folder, "-o", first});
  const Outcome from_bundle = Run({"compile", "--output", second, bundle});
  ASSERT_EQ(from_folder.status, kExitOk) << from_folder.err;
  ASSERT_EQ(from_bundle.status, kExitOk) << from_bundle.err;
  EXPECT_NE(from_folder.out.find(first), std::string::npos) << from_folder.out;
  const std::string bytes = ReadBytes(first);
  EXPECT_EQ(bytes, ReadBytes(second));
  const std::optional<theme::CompiledTheme> compiled =
      theme::ReadCompiledTheme(std::span(
          reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
  ASSERT_TRUE(compiled.has_value());
  EXPECT_EQ(compiled->id, "cat.lux.theme.harbour");
}

TEST_F(ThemeToolTest, CompileNamesTheOutputAfterTheThemeWhenGivenNone) {
  const std::filesystem::path previous = std::filesystem::current_path();
  const std::string folder = Valid("unnamed").string();
  std::filesystem::current_path(root_);
  const Outcome outcome = Run({"compile", folder});
  std::filesystem::current_path(previous);
  EXPECT_EQ(outcome.status, kExitOk) << outcome.err;
  EXPECT_TRUE(
      std::filesystem::exists(root_ / "cat.lux.theme.harbour-0.1.0.luxc"));
}

TEST_F(ThemeToolTest, CompileRefusesARejectedThemeAndWritesNothing) {
  Edit(manifest_, "remove", "/id", base::JsonValue{});
  const std::string output = (root_ / "never.luxc").string();
  const Outcome outcome =
      Run({"compile", Folder("bad", Files(PassingColours())).string(), "-o",
           output});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, CompileRefusesMoreCombinationsThanAPlayerEmbeds) {
  for (int index = 0; index < 7; ++index) {
    Edit(manifest_, "set", absl::StrCat("/options/extra", index),
         Parse(R"({"values":["a","b"],"default":"a"})"));
  }
  const std::string output = (root_ / "many.luxc").string();
  const Outcome outcome =
      Run({"compile", Folder("many", Files(PassingColours())).string(), "-o",
           output});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("[theme.compile.options]"), std::string::npos)
      << outcome.err;
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, ACorruptBundleIsRejected) {
  const std::string bundle = (root_ / "corrupt.lux").string();
  std::ofstream(bundle, std::ios::binary) << R"({"bundle":1,"files":)";
  const Outcome outcome = Run({"check", bundle});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("[theme.json."), std::string::npos) << outcome.err;
}

TEST_F(ThemeToolTest, AMissingInputIsAUsageError) {
  const Outcome outcome = Run({"check", (root_ / "absent").string()});
  EXPECT_EQ(outcome.status, kExitUsage);
  EXPECT_NE(outcome.err.find("[theme.input.missing]"), std::string::npos)
      << outcome.err;
}

TEST_F(ThemeToolTest, JsonOutputListsEveryDiagnosticForMachines) {
  Edit(manifest_, "remove", "/icons/play", base::JsonValue{});
  const std::string folder =
      Folder("json", Files(ContrastWarningColours())).string();
  const Outcome outcome = Run({"check", "--json", folder});
  EXPECT_EQ(outcome.status, kExitOk);
  EXPECT_TRUE(outcome.err.empty()) << outcome.err;
  const auto document = base::ParseJson(outcome.out, {});
  ASSERT_TRUE(document.ok()) << outcome.out;
  EXPECT_EQ(*std::get_if<std::string>(&document->Find("command")->value),
            "check");
  EXPECT_EQ(*std::get_if<bool>(&document->Find("ok")->value), true);
  EXPECT_EQ(*std::get_if<bool>(&document->Find("strict")->value), false);
  const auto* diagnostics = std::get_if<base::JsonValue::Array>(
      &document->Find("diagnostics")->value);
  ASSERT_NE(diagnostics, nullptr);
  bool omitted = false;
  bool contrast = false;
  for (const base::JsonValue& entry : *diagnostics) {
    const std::string& rule =
        *std::get_if<std::string>(&entry.Find("rule")->value);
    omitted = omitted || rule == "theme.icon.omitted";
    contrast = contrast || rule == "theme.contrast.warning";
    EXPECT_EQ(*std::get_if<std::string>(&entry.Find("severity")->value),
              "warning");
    EXPECT_NE(entry.Find("file"), nullptr);
    EXPECT_NE(entry.Find("member"), nullptr);
    EXPECT_NE(entry.Find("message"), nullptr);
  }
  EXPECT_TRUE(omitted);
  EXPECT_TRUE(contrast);
}

TEST_F(ThemeToolTest, JsonOutputReportsARejectionAndAPackedDigest) {
  Edit(manifest_, "remove", "/id", base::JsonValue{});
  const Outcome rejected =
      Run({"check", "--json", Folder("jr", Files(PassingColours())).string()});
  EXPECT_EQ(rejected.status, kExitRejected);
  const auto document = base::ParseJson(rejected.out, {});
  ASSERT_TRUE(document.ok());
  EXPECT_EQ(*std::get_if<bool>(&document->Find("ok")->value), false);
  EXPECT_NE(rejected.out.find("\"errors\":"), std::string::npos);

  Edit(manifest_, "set", "/id",
       base::JsonValue{std::string("cat.lux.theme.harbour")});
  const std::string output = (root_ / "json.lux").string();
  const Outcome packed = Run({"pack", "--json", "-o", output,
                              Folder("jp", Files(PassingColours())).string()});
  ASSERT_EQ(packed.status, kExitOk) << packed.out;
  const auto result = base::ParseJson(packed.out, {});
  ASSERT_TRUE(result.ok());
  EXPECT_EQ(*std::get_if<std::string>(&result->Find("output")->value), output);
  EXPECT_EQ(
      std::get_if<std::string>(&result->Find("digest")->value)->substr(0, 7),
      "sha256:");
}

class LottieImportTest : public ThemeToolTest {
 protected:
  [[nodiscard]] Outcome Import(const std::string& slot,
                               const std::string& lottie,
                               std::vector<std::string> extra = {}) {
    std::filesystem::remove_all(imported_);
    const std::filesystem::path input = root_ / "in.json";
    std::filesystem::create_directories(root_);
    std::ofstream(input, std::ios::binary) << lottie;
    std::vector<std::string> arguments = {"import-lottie", "--slot", slot};
    arguments.insert(arguments.end(), extra.begin(), extra.end());
    arguments.insert(arguments.end(),
                     {"-o", imported_.string(), input.string()});
    return Run(arguments);
  }

  [[nodiscard]] base::JsonValue Imported() const {
    return Parse(ReadBytes(imported_ / "animation.json"));
  }

  [[nodiscard]] theme::ThemeFiles FilesWithImport(
      const std::string& slot,
      const std::map<std::string, std::string>& icons) {
    const base::JsonValue document = Imported();
    Edit(manifest_, "set", "/animations/" + slot, *document.Find("animation"));
    const base::JsonValue* decorations = document.Find("decorations");
    const auto* entries =
        decorations == nullptr
            ? nullptr
            : std::get_if<base::JsonValue::Object>(&decorations->value);
    if (entries != nullptr) {
      for (const base::JsonMember& entry : *entries) {
        Edit(manifest_, "set", "/decorations/" + entry.key, entry.value);
      }
    }
    theme::ThemeFiles files = Files(PassingColours());
    for (const auto& [path, svg] : icons) {
      files[path] = svg;
    }
    if (std::filesystem::exists(imported_ / "decorations")) {
      for (const auto& entry :
           std::filesystem::directory_iterator(imported_ / "decorations")) {
        files["decorations/" + entry.path().filename().string()] =
            ReadBytes(entry.path());
      }
    }
    return files;
  }

  void SetUp() override {
    ThemeToolTest::SetUp();
    imported_ = root_ / "imported";
  }

  std::filesystem::path imported_;
};

TEST_F(LottieImportTest, APlayPauseExportConvertsAndPassesCheck) {
  const Outcome outcome = Import("playPause", PlayPauseLottie());
  ASSERT_EQ(outcome.status, kExitOk) << outcome.err;
  const base::JsonValue document = Imported();
  const base::JsonValue* animation = document.Find("animation");
  ASSERT_NE(animation, nullptr);
  const auto* tracks =
      std::get_if<base::JsonValue::Array>(&animation->Find("tracks")->value);
  ASSERT_NE(tracks, nullptr);
  ASSERT_EQ(tracks->size(), 2U);
  EXPECT_EQ(*std::get_if<std::string>(&(*tracks)[0].Find("property")->value),
            "scale");
  EXPECT_EQ(*std::get_if<std::string>(&(*tracks)[1].Find("property")->value),
            "path");
  EXPECT_EQ(*std::get_if<std::string>(&(*tracks)[1].Find("target")->value),
            "icon");
  const theme::ThemeFiles files = FilesWithImport(
      "playPause", {{"icons/play.svg", std::string(kGlyphIcon)},
                    {"icons/pause.svg", std::string(kGlyphIcon)}});
  const Outcome check = Run({"check", Folder("converted", files).string()});
  EXPECT_EQ(check.status, kExitOk) << check.err;
}

TEST_F(LottieImportTest, TheKeyframesKeepTheirTimeAndEasing) {
  ASSERT_EQ(Import("playPause", PlayPauseLottie()).status, kExitOk);
  const std::string text = ReadBytes(imported_ / "animation.json");
  EXPECT_NE(text.find(R"("duration_ms":200)"), std::string::npos) << text;
  EXPECT_NE(text.find(R"("easing":[0.2,0,0.4,1],"value":[1.15,1.15])"),
            std::string::npos)
      << text;
  EXPECT_NE(text.find(R"("at":0.5)"), std::string::npos) << text;
  EXPECT_NE(text.find(R"("value":"play")"), std::string::npos) << text;
  EXPECT_NE(text.find(R"("value":"pause")"), std::string::npos) << text;
}

TEST_F(LottieImportTest, ConversionIsByteIdenticalAcrossRuns) {
  ASSERT_EQ(Import("playPause", PlayPauseLottie()).status, kExitOk);
  const std::string first = ReadBytes(imported_ / "animation.json");
  ASSERT_EQ(Import("playPause", PlayPauseLottie()).status, kExitOk);
  EXPECT_EQ(first, ReadBytes(imported_ / "animation.json"));
}

TEST_F(LottieImportTest, AMiddleOutlineBecomesADecoration) {
  base::JsonValue lottie = Parse(PlayPauseLottie());
  Edit(lottie, "set", "/layers/0/shapes/0/it/0/ks/k/0/t", Parse("0"));
  Edit(lottie, "set", "/layers/0/shapes/0/it/0/ks/k/1/t", Parse("6"));
  Edit(lottie, "set", "/layers/0/shapes/0/it/0/ks/k/2",
       Parse(R"({"t":12,"s":[{"i":[[0,0],[0,0],[0,0],[0,0]],)"
             R"("o":[[0,0],[0,0],[0,0],[0,0]],)"
             R"("v":[[7,4],[17,4],[17,20],[7,20]],"c":true}]})"));
  Edit(lottie, "set", "/layers/0/shapes/0/it/0/ks/k/1/s",
       Parse(R"([{"i":[[0,0],[0,0],[0,0],[0,0]],)"
             R"("o":[[0,0],[0,0],[0,0],[0,0]],)"
             R"("v":[[6,6],[19,12],[19,13],[6,18]],"c":true}])"));
  const Outcome outcome = Import("playPause", Serialise(lottie));
  ASSERT_EQ(outcome.status, kExitOk) << outcome.err;
  EXPECT_TRUE(
      std::filesystem::exists(imported_ / "decorations" / "morph_icon_1.svg"));
  const std::string svg =
      ReadBytes(imported_ / "decorations" / "morph_icon_1.svg");
  EXPECT_NE(svg.find(R"(<path id="glyph" d="M 6 6 C 6 6 19 12 19 12)"),
            std::string::npos)
      << svg;
  const theme::ThemeFiles files = FilesWithImport(
      "playPause", {{"icons/play.svg", std::string(kGlyphIcon)},
                    {"icons/pause.svg", std::string(kGlyphIcon)}});
  const Outcome check = Run({"check", Folder("morph", files).string()});
  EXPECT_EQ(check.status, kExitOk) << check.err;
}

TEST_F(LottieImportTest, ColoursNeedATokenMapping) {
  const Outcome unmapped = Import("loading", std::string(kLoadingLottie));
  EXPECT_EQ(unmapped.status, kExitRejected);
  EXPECT_NE(unmapped.err.find("[lottie.colour]"), std::string::npos)
      << unmapped.err;
  EXPECT_NE(unmapped.err.find("#ff0000"), std::string::npos) << unmapped.err;
  EXPECT_FALSE(std::filesystem::exists(imported_ / "animation.json"));
  const Outcome mapped = Import("loading", std::string(kLoadingLottie),
                                {"--colour", "#FF0000={color.accent.played}",
                                 "--colour=#0000ff={color.text.primary}"});
  ASSERT_EQ(mapped.status, kExitOk) << mapped.err;
  const std::string text = ReadBytes(imported_ / "animation.json");
  EXPECT_NE(text.find(R"("value":"{color.accent.played}")"), std::string::npos)
      << text;
  EXPECT_NE(text.find(R"("property":"trim")"), std::string::npos) << text;
  EXPECT_NE(text.find(R"("target":"icon.arc")"), std::string::npos) << text;
  const theme::ThemeFiles files = FilesWithImport("loading", {});
  const Outcome check = Run({"check", Folder("loading", files).string()});
  EXPECT_EQ(check.status, kExitOk) << check.err;
}

TEST_F(LottieImportTest, FeaturesAThemeCannotPlayAreRejectedByName) {
  const std::vector<Rejection> cases = {
      {"expression", "set", "/layers/0/ks/o",
       R"({"a":0,"k":100,"x":"var $bm_rt = time"})", "lottie.expression",
       "expression"},
      {"image layer", "set", "/layers/0/ty", "2", "lottie.layer.type",
       "image layers"},
      {"text layer", "set", "/layers/0/ty", "5", "lottie.layer.type",
       "text layers"},
      {"layer type out of range", "set", "/layers/0/ty", "4e93",
       "lottie.layer.type", "use shape layers"},
      {"gradient stop count out of range", "set", "/layers/0/shapes/0/it/1",
       R"({"ty":"gf","g":{"p":4e93,"k":{"a":0,"k":[0,0,0,0]}}})",
       "lottie.gradient", "no stops"},
      {"precomposition", "set", "/layers/0/ty", "0", "lottie.layer.type",
       "precomposition layers"},
      {"matte", "set", "/layers/0/tt", "1", "lottie.matte", "mattes"},
      {"time remapping", "set", "/layers/0/tm", R"({"a":0,"k":0})",
       "lottie.time_remap", "time remapping"},
      {"effect", "set", "/layers/0/ef", R"([{"ty":5,"nm":"Blur"}])",
       "lottie.effects", "effects"},
      {"mask", "set", "/layers/0/hasMask", "true", "lottie.mask", "masks"},
      {"parent", "set", "/layers/0/parent", "2", "lottie.parent", "parenting"},
      {"image asset", "set", "/assets",
       R"([{"id":"image_0","w":10,"h":10,"p":"x.png"}])", "lottie.assets",
       "images"},
      {"layer start", "set", "/layers/0/st", "3", "lottie.layer.timing",
       "start time"},
      {"hold keyframe", "set", "/layers/0/ks/s/k/0/h", "1",
       "lottie.keyframe.hold", "hold keyframes"},
      {"unnamed target", "set", "/layers/0/nm", R"("Layer 1")",
       "lottie.layer.name", "named for what it animates"},
      {"animated group transform", "set", "/layers/0/shapes/0/it/1/o",
       R"({"a":1,"k":[{"t":0,"s":[100]},{"t":12,"s":[0]}]})",
       "lottie.group.transform", "group transform"},
      {"split position", "set", "/layers/0/ks/p",
       R"({"s":true,"x":{"a":0,"k":1},"y":{"a":0,"k":1}})",
       "lottie.position.split", "separate dimensions"},
  };
  for (const Rejection& rejection : cases) {
    base::JsonValue lottie = Parse(PlayPauseLottie());
    Edit(lottie, rejection.operation, rejection.pointer,
         Parse(rejection.value));
    const Outcome outcome = Import("playPause", Serialise(lottie));
    EXPECT_EQ(outcome.status, kExitRejected) << rejection.name;
    EXPECT_NE(outcome.err.find("[" + rejection.rule + "]"), std::string::npos)
        << rejection.name << ": " << outcome.err;
    EXPECT_NE(outcome.err.find(rejection.phrase), std::string::npos)
        << rejection.name << ": " << outcome.err;
    EXPECT_FALSE(std::filesystem::exists(imported_ / "animation.json"))
        << rejection.name;
  }
}

TEST_F(LottieImportTest, EveryRejectedFeatureIsReportedInOnePass) {
  base::JsonValue lottie = Parse(PlayPauseLottie());
  Edit(lottie, "set", "/layers/0/tt", Parse("1"));
  Edit(lottie, "set", "/layers/0/tm", Parse(R"({"a":0,"k":0})"));
  Edit(lottie, "set", "/layers/0/ks/o", Parse(R"({"a":0,"k":100,"x":"time"})"));
  const Outcome outcome = Import("playPause", Serialise(lottie));
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("[lottie.matte]"), std::string::npos)
      << outcome.err;
  EXPECT_NE(outcome.err.find("[lottie.time_remap]"), std::string::npos)
      << outcome.err;
  EXPECT_NE(outcome.err.find("[lottie.expression]"), std::string::npos)
      << outcome.err;
}

TEST_F(LottieImportTest, TheSlotAndItsDurationAreChecked) {
  const Outcome unknown = Import("sparkle", PlayPauseLottie());
  EXPECT_EQ(unknown.status, kExitRejected);
  EXPECT_NE(unknown.err.find("[lottie.slot]"), std::string::npos)
      << unknown.err;
  EXPECT_NE(unknown.err.find("playPause"), std::string::npos) << unknown.err;
  base::JsonValue lottie = Parse(PlayPauseLottie());
  Edit(lottie, "set", "/op", Parse("600"));
  Edit(lottie, "set", "/layers/0/op", Parse("600"));
  const Outcome long_run = Import("playPause", Serialise(lottie));
  EXPECT_EQ(long_run.status, kExitRejected);
  EXPECT_NE(long_run.err.find("[lottie.duration]"), std::string::npos)
      << long_run.err;
}

TEST_F(LottieImportTest, AFileThatAnimatesNothingIsRejected) {
  base::JsonValue lottie = Parse(PlayPauseLottie());
  Edit(lottie, "set", "/layers/0/ks/s", Parse(R"({"a":0,"k":[100,100]})"));
  Edit(lottie, "set", "/layers/0/shapes/0/it/0/ks",
       Parse(R"({"a":0,"k":{"i":[[0,0],[0,0]],"o":[[0,0],[0,0]],)"
             R"("v":[[1,1],[2,2]],"c":false}})"));
  const Outcome outcome = Import("playPause", Serialise(lottie));
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("[lottie.empty]"), std::string::npos)
      << outcome.err;
}

TEST_F(LottieImportTest, ABrokenFileIsRejectedWithoutWritingAnything) {
  const Outcome outcome = Import("playPause", "{not json");
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_NE(outcome.err.find("[lottie.json]"), std::string::npos)
      << outcome.err;
  EXPECT_FALSE(std::filesystem::exists(imported_));
}

TEST_F(LottieImportTest, ImportReportsItsResultInTextAndJson) {
  const Outcome text = Import("playPause", PlayPauseLottie());
  ASSERT_EQ(text.status, kExitOk) << text.err;
  EXPECT_NE(text.out.find("animation.json: written with 0 warnings"),
            std::string::npos)
      << text.out;
  const Outcome json = Import("playPause", PlayPauseLottie(), {"--json"});
  ASSERT_EQ(json.status, kExitOk) << json.err;
  const auto result = base::ParseJson(json.out, {});
  ASSERT_TRUE(result.ok()) << json.out;
  EXPECT_EQ(*std::get_if<std::string>(&result->Find("command")->value),
            "import-lottie");
  EXPECT_EQ(result->Find("digest"), nullptr);
  EXPECT_NE(result->Find("output"), nullptr);
  const Outcome rejected = Import("sparkle", PlayPauseLottie(), {"--json"});
  EXPECT_EQ(rejected.status, kExitRejected);
  const auto failure = base::ParseJson(rejected.out, {});
  ASSERT_TRUE(failure.ok()) << rejected.out;
  EXPECT_NE(rejected.out.find("lottie.slot"), std::string::npos)
      << rejected.out;
}

TEST_F(LottieImportTest, ImportUsageErrorsExitWithTwo) {
  const std::string input = (root_ / "in.json").string();
  EXPECT_EQ(Run({"import-lottie"}).status, kExitUsage);
  EXPECT_EQ(Run({"import-lottie", "-o", "x", input}).status, kExitUsage);
  EXPECT_EQ(Run({"import-lottie", "--slot", "playPause", input}).status,
            kExitUsage);
  EXPECT_EQ(Run({"import-lottie", "--slot", "playPause", "-o", "x", "--strict",
                 input})
                .status,
            kExitUsage);
  EXPECT_EQ(Run({"import-lottie", "--slot", "playPause", "-o", "x", "--colour",
                 "red={color.a}", input})
                .status,
            kExitUsage);
  EXPECT_EQ(Run({"import-lottie", "--slot", "playPause", "-o", "x", "--colour",
                 "#ff0000=color.a", input})
                .status,
            kExitUsage);
  EXPECT_EQ(Run({"import-lottie", "--slot", "playPause", "-o", "x", "--colour",
                 "#ff0000", input})
                .status,
            kExitUsage);
  const Outcome missing =
      Run({"import-lottie", "--slot", "playPause", "-o", (root_ / "o").string(),
           (root_ / "none.json").string()});
  EXPECT_EQ(missing.status, kExitUsage);
  EXPECT_NE(missing.err.find("[theme.input.missing]"), std::string::npos)
      << missing.err;
}

TEST_F(ThemeToolTest, EveryCorpusCaseGivesItsExpectedDiagnostics) {
  const std::vector<CorpusCase> cases = LoadCorpus();
  ASSERT_FALSE(cases.empty());
  for (const CorpusCase& corpus_case : cases) {
    const std::filesystem::path folder = Materialise(corpus_case);
    std::vector<std::string> arguments = {"check", "--json"};
    if (corpus_case.official) {
      arguments.emplace_back("--strict");
    }
    arguments.push_back(folder.string());
    const Outcome outcome = Run(arguments);
    std::filesystem::remove_all(folder);
    const auto document = base::ParseJson(outcome.out, {});
    ASSERT_TRUE(document.ok()) << corpus_case.name << "\n" << outcome.out;
    const auto* diagnostics = std::get_if<base::JsonValue::Array>(
        &document->Find("diagnostics")->value);
    ASSERT_NE(diagnostics, nullptr) << corpus_case.name;
    std::vector<std::string> actual;
    for (const base::JsonValue& entry : *diagnostics) {
      std::string rule = theme::corpus_testing::Text(entry, "rule");
      if (rule == "theme.icon.omitted") {
        if (!corpus_case.official) {
          continue;
        }
        rule = "theme.icon.required";
      }
      actual.push_back(theme::corpus_testing::Text(entry, "severity") + " " +
                       rule + " " + theme::corpus_testing::Text(entry, "file") +
                       " " + theme::corpus_testing::Text(entry, "member"));
    }
    std::ranges::sort(actual);
    EXPECT_EQ(actual, corpus_case.expected) << corpus_case.name;
    EXPECT_EQ(outcome.status,
              corpus_case.expected.empty() ? kExitOk : kExitRejected)
        << corpus_case.name;
  }
}

TEST_F(ThemeToolTest, UsageErrorsExitWithTwo) {
  EXPECT_EQ(Run({}).status, kExitUsage);
  EXPECT_EQ(Run({"verify", "x"}).status, kExitUsage);
  EXPECT_EQ(Run({"check"}).status, kExitUsage);
  EXPECT_EQ(Run({"check", "--bogus", "x"}).status, kExitUsage);
  EXPECT_EQ(Run({"check", "a", "b"}).status, kExitUsage);
  EXPECT_EQ(Run({"check", "-o", "x", "y"}).status, kExitUsage);
  EXPECT_EQ(Run({"pack", "x", "-o"}).status, kExitUsage);
  EXPECT_NE(Run({"check"}).err.find("usage: lux-theme"), std::string::npos);
}

TEST_F(ThemeToolTest, HelpPrintsTheUsage) {
  const Outcome outcome = Run({"--help"});
  EXPECT_EQ(outcome.status, kExitOk);
  EXPECT_NE(outcome.out.find("usage: lux-theme check"), std::string::npos);
}

}
}
