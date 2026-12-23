#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "absl/strings/escaping.h"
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
    for (std::string name : theme::EmbeddedContract().replaceable_icons) {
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
  const std::string output = (root_ / "font.luxtheme").string();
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
  const std::string bundle = (root_ / "handmade.luxtheme").string();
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
  const std::string output = (root_ / "never-font.luxtheme").string();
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

TEST_F(ThemeToolTest, PackIsByteIdenticalAcrossRunsAndPrintsTheDigest) {
  const std::string folder = Valid("pack").string();
  const std::string first = (root_ / "first.luxtheme").string();
  const std::string second = (root_ / "second.luxtheme").string();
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
  const std::string output = (root_ / "play.luxtheme").string();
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
      std::filesystem::exists(root_ / "cat.lux.theme.harbour-0.1.0.luxtheme"));
}

TEST_F(ThemeToolTest, CheckingAPackedBundleGivesTheFolderDiagnostics) {
  Edit(manifest_, "remove", "/icons/play", base::JsonValue{});
  const std::string folder =
      Folder("both", Files(ContrastWarningColours())).string();
  const std::string bundle = (root_ / "both.luxtheme").string();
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
  const std::string output = (root_ / "never.luxtheme").string();
  const Outcome outcome = Run(
      {"pack", Folder("bad", Files(PassingColours())).string(), "-o", output});
  EXPECT_EQ(outcome.status, kExitRejected);
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, StrictPackRefusesAWarningTheLooseCheckAllows) {
  Edit(manifest_, "remove", "/icons/play", base::JsonValue{});
  const std::string folder = Folder("loose", Files(PassingColours())).string();
  const std::string output = (root_ / "loose.luxtheme").string();
  EXPECT_EQ(Run({"pack", "--strict", folder, "-o", output}).status,
            kExitRejected);
  EXPECT_FALSE(std::filesystem::exists(output));
  EXPECT_EQ(Run({"pack", folder, "-o", output}).status, kExitOk);
  EXPECT_TRUE(std::filesystem::exists(output));
}

TEST_F(ThemeToolTest, PackTakesAFolderNotABundle) {
  const std::string bundle = (root_ / "in.luxtheme").string();
  ASSERT_EQ(Run({"pack", Valid("source").string(), "-o", bundle}).status,
            kExitOk);
  const Outcome outcome = Run({"pack", bundle, "-o", (root_ / "out").string()});
  EXPECT_EQ(outcome.status, kExitUsage);
  EXPECT_FALSE(std::filesystem::exists(root_ / "out"));
}

TEST_F(ThemeToolTest, ACorruptBundleIsRejected) {
  const std::string bundle = (root_ / "corrupt.luxtheme").string();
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
  const std::string output = (root_ / "json.luxtheme").string();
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
