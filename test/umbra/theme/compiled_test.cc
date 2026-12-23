#include "umbra/theme/compiled.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "theme_test_support.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiler.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/options.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using manifest_testing::Edit;
using manifest_testing::FilesFor;
using manifest_testing::Parse;
using manifest_testing::ReadText;
using manifest_testing::Serialise;
using testing_support::Describe;
using testing_support::HasRule;

std::map<std::string, std::string> PassingColours() {
  return {{"color.surface.base", "\"#101010\""},
          {"color.surface.elevated", "\"#1c1c1c\""},
          {"color.text.primary", "\"#ffffff\""},
          {"color.text.secondary", "\"#d0d0d0\""},
          {"color.control.background", "\"#202020\""},
          {"color.control.foreground", "\"#ffffff\""},
          {"color.control.hover", "\"#303030\""},
          {"color.control.pressed", "\"#101010\""},
          {"color.control.disabled", "\"#404040\""},
          {"color.text.disabled", "\"#808080\""},
          {"color.focus.ring", "\"#80c0ff\""}};
}

std::span<const std::uint8_t> Bytes(const std::string& data) {
  return {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()};
}

struct Blob {
  std::string data;

  Blob& Number(std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
      data.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
    return *this;
  }

  Blob& Text(std::string_view text) {
    Number(static_cast<std::uint32_t>(text.size()));
    data.append(text);
    return *this;
  }
};

Blob Header() {
  Blob blob{.data = std::string(kCompiledMagic)};
  blob.Number(kCompiledFormat)
      .Number(kProjectionSchema)
      .Number(kThemeSectionCount)
      .Text("cat.example.blob");
  return blob;
}

Blob& Option(Blob& blob, std::string_view name,
             std::initializer_list<std::string_view> values,
             std::uint32_t initial) {
  blob.Text(name).Number(static_cast<std::uint32_t>(values.size()));
  for (const std::string_view value : values) {
    blob.Text(value);
  }
  return blob.Number(initial);
}

Blob& Body(Blob& blob) {
  return blob.Number(1).Text("{}").Number(1).Number(1).Number(0);
}

Blob& Tables(Blob& blob) { return Body(blob.Number(0).Number(0)); }

Blob& LayoutWithItem(Blob& blob, std::uint32_t kind, std::uint32_t grow) {
  blob.Number(1).Text("bar").Number(1).Text("desktop").Number(0).Text("");
  blob.Number(1).Text("bottom").Text("scrim").Number(1).Number(1);
  return blob.Number(kind).Text("").Number(grow);
}

void Variants(Blob& blob, std::uint32_t count, std::uint32_t text) {
  blob.Number(count);
  for (std::uint32_t index = 0; index < count * kThemeSectionCount; ++index) {
    blob.Number(text);
  }
}

class CompiledThemeTest : public testing::Test {
 protected:
  void SetUp() override {
    manifest_ = Parse(
        ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/harbour.theme.json")));
  }

  [[nodiscard]] std::unique_ptr<ThemeResolver> Resolver() {
    std::unique_ptr<ThemeResolver> resolver = ThemeResolver::Create(
        FilesFor(Serialise(manifest_), EmbeddedContract(), PassingColours()),
        EmbeddedContract(), diagnostics_);
    EXPECT_NE(resolver, nullptr) << Describe(diagnostics_);
    return resolver;
  }

  [[nodiscard]] std::string Compiled() {
    const std::unique_ptr<ThemeResolver> resolver = Resolver();
    const std::optional<std::string> compiled =
        resolver == nullptr ? std::nullopt
                            : CompileTheme(*resolver, diagnostics_);
    EXPECT_TRUE(compiled.has_value()) << Describe(diagnostics_);
    return compiled.value_or("");
  }

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      const std::string& data, const std::vector<std::string>& entries,
      Palette palette = Palette::kSrgb) {
    std::optional<CompiledTheme> theme = ReadCompiledTheme(Bytes(data));
    if (!theme.has_value()) {
      ADD_FAILURE() << "the compiled theme cannot be read";
      return nullptr;
    }
    return OpenCompiledTheme(*std::move(theme), entries, palette, diagnostics_);
  }

  base::JsonValue manifest_;
  std::vector<Diagnostic> diagnostics_;
};

TEST_F(CompiledThemeTest, EveryOptionAndPaletteMatchesTheResolver) {
  const std::string data = Compiled();
  const std::unique_ptr<ThemeResolver> resolver = Resolver();
  ASSERT_NE(resolver, nullptr);
  const OptionDeclarations declared = resolver->Options();
  ASSERT_FALSE(declared.empty());
  std::vector<std::vector<std::string>> combinations = {{}};
  for (const auto& [name, option] : declared) {
    std::vector<std::vector<std::string>> next;
    for (const std::vector<std::string>& entries : combinations) {
      for (const std::string& value : option.values) {
        next.push_back(entries);
        next.back().push_back(absl::StrCat(name, "=", value));
      }
    }
    combinations = std::move(next);
  }
  ASSERT_GT(combinations.size(), 1U);
  for (const std::vector<std::string>& entries : combinations) {
    for (const Palette palette : kPalettes) {
      Selection selection;
      selection.options = entries;
      selection.palette = palette;
      const std::shared_ptr<const ResolvedTheme> expected =
          resolver->Resolve(selection, diagnostics_);
      ASSERT_NE(expected, nullptr) << Describe(diagnostics_);
      const std::unique_ptr<ThemeFeed> feed = Open(data, entries, palette);
      ASSERT_NE(feed, nullptr) << Describe(diagnostics_);
      EXPECT_EQ(feed->Bodies(), ProjectTheme(*expected))
          << absl::StrCat(entries.front(), " ", entries.back(), " ",
                          PaletteIdentifier(palette));
    }
  }
}

TEST_F(CompiledThemeTest, EveryContrastAndMotionContextMatchesTheResolver) {
  const std::string data = Compiled();
  const std::unique_ptr<ThemeResolver> resolver = Resolver();
  ASSERT_NE(resolver, nullptr);
  const std::unique_ptr<ThemeFeed> feed = Open(data, {"accent=amber"});
  ASSERT_NE(feed, nullptr) << Describe(diagnostics_);
  for (const FeedContexts& contexts : kCompiledContexts) {
    for (const Palette palette : kPalettes) {
      Selection selection;
      selection.options = {"accent=amber"};
      selection.palette = palette;
      selection.contexts.high_contrast = contexts.high_contrast;
      selection.contexts.reduced_motion = contexts.reduced_motion;
      const std::shared_ptr<const ResolvedTheme> expected =
          resolver->Resolve(selection, diagnostics_);
      ASSERT_NE(expected, nullptr) << Describe(diagnostics_);
      ASSERT_TRUE(feed->SelectPalette(palette, diagnostics_));
      ASSERT_TRUE(feed->SelectContexts(contexts, diagnostics_));
      EXPECT_EQ(feed->Bodies(), ProjectTheme(*expected))
          << contexts.high_contrast << contexts.reduced_motion << " "
          << PaletteIdentifier(palette);
    }
  }
}

TEST_F(CompiledThemeTest, TheLayoutsSurviveCompiling) {
  const std::string data = Compiled();
  const std::unique_ptr<ThemeResolver> resolver = Resolver();
  ASSERT_NE(resolver, nullptr);
  const std::unique_ptr<ThemeFeed> feed = Open(data, {});
  ASSERT_NE(feed, nullptr) << Describe(diagnostics_);
  ASSERT_FALSE(resolver->Layouts().layouts.empty());
  ASSERT_FALSE(resolver->Layouts().defaults.empty());
  EXPECT_EQ(feed->Layouts().layouts, resolver->Layouts().layouts);
  EXPECT_EQ(feed->Layouts().defaults, resolver->Layouts().defaults);
}

TEST_F(CompiledThemeTest, ChangingThePaletteKeepsTheChosenOptions) {
  const std::string data = Compiled();
  const std::unique_ptr<ThemeFeed> feed = Open(data, {"accent=amber"});
  const std::unique_ptr<ThemeFeed> expected =
      Open(data, {"accent=amber"}, Palette::kDisplayP3);
  ASSERT_NE(feed, nullptr);
  ASSERT_NE(expected, nullptr);
  EXPECT_NE(feed->Bodies(), expected->Bodies());
  ASSERT_TRUE(feed->SelectPalette(Palette::kDisplayP3, diagnostics_));
  EXPECT_EQ(feed->Bodies(), expected->Bodies());
}

TEST_F(CompiledThemeTest, OptionEntriesAreRefusedAsTheResolverRefusesThem) {
  const std::string data = Compiled();
  const std::array<std::pair<std::vector<std::string>, std::string>, 3> cases =
      {{{{"accent"}, "theme.option.entry"},
        {{"accent=amber", "accent=amber"}, "theme.option.duplicate"},
        {{"accent=purple"}, "theme.option.value"}}};
  for (const auto& [entries, rule] : cases) {
    diagnostics_.clear();
    EXPECT_EQ(Open(data, entries), nullptr) << rule;
    EXPECT_TRUE(HasRule(diagnostics_, rule)) << Describe(diagnostics_);
  }
}

TEST_F(CompiledThemeTest, AnOptionTheThemeDoesNotDeclareIsIgnored) {
  const std::string data = Compiled();
  const std::unique_ptr<ThemeFeed> plain = Open(data, {});
  const std::unique_ptr<ThemeFeed> extra =
      Open(data, {"unknown=anything", "unknown=again"});
  ASSERT_NE(plain, nullptr);
  ASSERT_NE(extra, nullptr) << Describe(diagnostics_);
  EXPECT_EQ(plain->Bodies(), extra->Bodies());
}

TEST_F(CompiledThemeTest, CompilingTwiceGivesTheSameBytesAndSharesTexts) {
  const std::string data = Compiled();
  EXPECT_EQ(data, Compiled());
  const std::optional<CompiledTheme> theme = ReadCompiledTheme(Bytes(data));
  ASSERT_TRUE(theme.has_value());
  EXPECT_LT(theme->bodies.size(), theme->variants.size() * kThemeSectionCount);
  size_t pieces = 0;
  for (const std::vector<std::uint32_t>& body : theme->bodies) {
    pieces += body.size();
  }
  EXPECT_LT(theme->fragments.size(), pieces);
}

TEST_F(CompiledThemeTest, ACompiledThemeHoldsABoundedNumberOfCombinations) {
  for (int index = 0; index < 7; ++index) {
    Edit(manifest_, "set", absl::StrCat("/options/extra", index),
         Parse(R"({"values":["a","b"],"default":"a"})"));
  }
  const std::unique_ptr<ThemeResolver> resolver = Resolver();
  ASSERT_NE(resolver, nullptr);
  EXPECT_FALSE(CompileTheme(*resolver, diagnostics_).has_value());
  EXPECT_TRUE(HasRule(diagnostics_, "theme.compile.options"))
      << Describe(diagnostics_);
}

TEST_F(CompiledThemeTest, EveryTruncationAndAnyTrailingByteIsRejected) {
  const std::string data = Compiled();
  ASSERT_TRUE(ReadCompiledTheme(Bytes(data)).has_value());
  for (size_t length = 0; length < data.size();
       length += length < 512 ? 1 : 97) {
    EXPECT_FALSE(ReadCompiledTheme(Bytes(data.substr(0, length))).has_value())
        << length;
  }
  EXPECT_FALSE(
      ReadCompiledTheme(Bytes(data.substr(0, data.size() - 1))).has_value());
  EXPECT_FALSE(ReadCompiledTheme(Bytes(data + '\0')).has_value());
}

TEST(CompiledThemeFormatTest, AWellFormedThemeIsRead) {
  Blob blob = Header();
  blob.Number(1);
  Option(blob, "tone", {"a", "b"}, 1);
  Tables(blob);
  Variants(blob, 24, 0);
  const std::optional<CompiledTheme> theme =
      ReadCompiledTheme(Bytes(blob.data));
  ASSERT_TRUE(theme.has_value());
  EXPECT_EQ(theme->id, "cat.example.blob");
  EXPECT_EQ(theme->options.at("tone").default_value, "b");
  EXPECT_EQ(CompiledVariantIndex(theme->options, {{"tone", "a"}},
                                 Palette::kRec2020, {}),
            8U);
  EXPECT_EQ(
      CompiledVariantIndex(theme->options, {}, Palette::kDisplayP3,
                           {.high_contrast = true, .reduced_motion = true}),
      19U);
}

TEST(CompiledThemeFormatTest, AnotherMagicFormatSchemaOrSectionCountIsRefused) {
  Blob good = Header();
  good.Number(0);
  Tables(good);
  Variants(good, 12, 0);
  ASSERT_TRUE(ReadCompiledTheme(Bytes(good.data)).has_value());
  for (const size_t at : {0U, 4U, 8U, 12U}) {
    std::string changed = good.data;
    changed.at(at) = static_cast<char>(changed.at(at) + 1);
    EXPECT_FALSE(ReadCompiledTheme(Bytes(changed)).has_value()) << at;
  }
}

TEST(CompiledThemeFormatTest, ABodyMayNotNameAnAbsentFragmentOrGrowUnbounded) {
  const std::string large(kMaxCompiledBodyBytes / 2 + 1, 'x');
  const auto read = [](std::string_view fragment,
                       std::initializer_list<std::uint32_t> pieces) {
    Blob blob = Header();
    blob.Number(0).Number(0).Number(0).Number(1).Text(fragment).Number(1);
    blob.Number(static_cast<std::uint32_t>(pieces.size()));
    for (const std::uint32_t piece : pieces) {
      blob.Number(piece);
    }
    Variants(blob, 12, 0);
    return ReadCompiledTheme(Bytes(blob.data)).has_value();
  };
  EXPECT_TRUE(read(large, {0}));
  EXPECT_FALSE(read(large, {0, 0}));
  EXPECT_FALSE(read("{}", {1}));
}

TEST(CompiledThemeFormatTest, ALayoutIsReadAndItsItemsAreChecked) {
  const auto read = [](std::uint32_t kind, std::uint32_t grow) {
    Blob blob = Header();
    blob.Number(0);
    Body(LayoutWithItem(blob, kind, grow).Number(0));
    Variants(blob, 12, 0);
    return ReadCompiledTheme(Bytes(blob.data)).has_value();
  };
  EXPECT_TRUE(read(static_cast<std::uint32_t>(LayoutItemKind::kSlot), 1));
  EXPECT_FALSE(read(static_cast<std::uint32_t>(LayoutItemKind::kSlot) + 1, 0));
  EXPECT_FALSE(read(0, 2));
}

TEST(CompiledThemeFormatTest, LayoutDefaultsAreSortedAndUnique) {
  Blob blob = Header();
  blob.Number(0).Number(0).Number(2);
  blob.Text("desktop").Text("bar").Text("desktop").Text("bar");
  Body(blob);
  Variants(blob, 12, 0);
  EXPECT_FALSE(ReadCompiledTheme(Bytes(blob.data)).has_value());
}

TEST(CompiledThemeFormatTest, InconsistentTablesAreRefused) {
  Blob text_out_of_range = Header();
  text_out_of_range.Number(0);
  Tables(text_out_of_range);
  Variants(text_out_of_range, 12, 1);

  Blob variant_count = Header();
  variant_count.Number(0);
  Tables(variant_count);
  Variants(variant_count, 3, 0);

  Blob initial_out_of_range = Header();
  initial_out_of_range.Number(1);
  Option(initial_out_of_range, "tone", {"a", "b"}, 2);
  Tables(initial_out_of_range);
  Variants(initial_out_of_range, 24, 0);

  Blob unsorted = Header();
  unsorted.Number(2);
  Option(unsorted, "tone", {"a"}, 0);
  Option(unsorted, "dock", {"a"}, 0);
  Tables(unsorted);
  Variants(unsorted, 12, 0);

  Blob too_many_values = Header();
  too_many_values.Number(1).Text("tone").Number(65);
  for (int index = 0; index < 65; ++index) {
    too_many_values.Text("a");
  }
  too_many_values.Number(0);
  Tables(too_many_values);
  Variants(too_many_values, 780, 0);

  Blob huge_count = Header();
  huge_count.Number(0).Number(0xFFFFFFFFU);

  for (const Blob* blob :
       {&text_out_of_range, &variant_count, &initial_out_of_range, &unsorted,
        &too_many_values, &huge_count}) {
    EXPECT_FALSE(ReadCompiledTheme(Bytes(blob->data)).has_value());
  }
}

}
}
