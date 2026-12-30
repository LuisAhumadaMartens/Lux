#include "umbra/theme/store.h"

#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::Describe;
using testing_support::HasRule;

constexpr std::string_view kClassic = "cat.lux.theme.classic";
constexpr std::string_view kEdge = "cat.lux.theme.edge";

std::string ReadOfficial(std::string_view name) {
  std::ifstream file(std::string(LUX_OFFICIAL_THEMES) + "/" + std::string(name),
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

class ThemeStoreTest : public testing::Test {
 protected:
  ThemeStoreTest() {
    const std::string classic = ReadOfficial("classic.luxc");
    const std::string edge = ReadOfficial("edge.luxc");
    classic_.assign(classic.begin(), classic.end());
    edge_.assign(edge.begin(), edge.end());
    built_in_ = {EmbeddedTheme{.id = kClassic, .compiled = classic_},
                 EmbeddedTheme{.id = kEdge, .compiled = edge_}};
  }

  static ThemeSelection Selection(std::string_view id, bool required = false) {
    return ThemeSelection{.id = id,
                          .options = {},
                          .palette = Palette::kSrgb,
                          .require_signature = required,
                          .trust = {}};
  }

  std::vector<std::uint8_t> classic_;
  std::vector<std::uint8_t> edge_;
  std::vector<EmbeddedTheme> built_in_;
  std::vector<Diagnostic> diagnostics_;
};

TEST_F(ThemeStoreTest, AnEmbeddedStoreReportsThatItVerifiesNoSignature) {
  const std::unique_ptr<ThemeStore> store = MakeEmbeddedThemeStore(built_in_);

  EXPECT_NE(store->Open(Selection(kEdge), diagnostics_), nullptr);
  EXPECT_TRUE(diagnostics_.empty()) << Describe(diagnostics_);

  EXPECT_NE(store->Open(Selection(kEdge, true), diagnostics_), nullptr);
  ASSERT_EQ(diagnostics_.size(), 1U) << Describe(diagnostics_);
  EXPECT_EQ(diagnostics_.front().rule, "theme.signature.unavailable");
  EXPECT_EQ(diagnostics_.front().severity, Severity::kError);
}

TEST_F(ThemeStoreTest, AnEmbeddedStoreOpensTheThemesOfTheBuild) {
  const std::unique_ptr<ThemeStore> store = MakeEmbeddedThemeStore(built_in_);

  EXPECT_EQ(store->Resolve(Selection("")), kClassic);
  EXPECT_EQ(store->Resolve(Selection(kEdge)), kEdge);
  EXPECT_NE(store->Open(Selection(""), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_NE(store->Open(Selection(kEdge, true), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_FALSE(store->NeedsSignature({}, kEdge));
  EXPECT_EQ(store->Open(Selection("cat.example.theme.nowhere"), diagnostics_),
            nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.library.unknown"))
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, AnEmbeddedStoreRegistersNothingAndSaysSo) {
  const std::unique_ptr<ThemeStore> store = MakeEmbeddedThemeStore(built_in_);
  const std::string bundle = ReadOfficial("classic.lux");
  RegisteredTheme registered;

  EXPECT_FALSE(store->Registers());
  EXPECT_FALSE(
      store->Register(RegistrationRequest{.bundle = bundle,
                                          .signature = {},
                                          .expected_digest = {},
                                          .require_signature = false,
                                          .allow_downgrade = false,
                                          .allow_publisher_change = true,
                                          .trust = {}},
                      registered, diagnostics_));
  EXPECT_TRUE(registered.id.empty());
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.unavailable"))
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, ABuildThatEmbedsAThemeTwiceOpensNothing) {
  built_in_.push_back(EmbeddedTheme{.id = kClassic, .compiled = classic_});
  const std::unique_ptr<ThemeStore> embedded =
      MakeEmbeddedThemeStore(built_in_);
  const std::unique_ptr<ThemeStore> runtime =
      MakeRuntimeThemeStore(built_in_, nullptr);

  EXPECT_EQ(embedded->Open(Selection(""), diagnostics_), nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.library.embedded"))
      << Describe(diagnostics_);
  diagnostics_.clear();
  EXPECT_EQ(runtime->Open(Selection(""), diagnostics_), nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.library.embedded"))
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, ARuntimeStoreReportsTheIdentityItRegistered) {
  const std::unique_ptr<ThemeStore> store =
      MakeRuntimeThemeStore(built_in_, nullptr);
  const std::string bundle = ReadOfficial("inline.lux");
  RegisteredTheme registered;

  EXPECT_TRUE(store->Registers());
  ASSERT_TRUE(
      store->Register(RegistrationRequest{.bundle = bundle,
                                          .signature = {},
                                          .expected_digest = {},
                                          .require_signature = false,
                                          .allow_downgrade = false,
                                          .allow_publisher_change = false,
                                          .trust = {}},
                      registered, diagnostics_))
      << Describe(diagnostics_);
  EXPECT_EQ(registered.id, "cat.lux.theme.inline");
  EXPECT_EQ(registered.version, "1.0.0");
  EXPECT_TRUE(store->NeedsSignature({}, registered.id));
  EXPECT_FALSE(store->NeedsSignature({}, kClassic));
  EXPECT_NE(store->Open(Selection(registered.id), diagnostics_), nullptr)
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, ARequiredSignatureSeesOnlyTheThemesOfTheBuild) {
  const std::unique_ptr<ThemeStore> store =
      MakeRuntimeThemeStore(built_in_, nullptr);
  const std::string bundle = ReadOfficial("inline.lux");
  RegisteredTheme registered;
  ASSERT_TRUE(
      store->Register(RegistrationRequest{.bundle = bundle,
                                          .signature = {},
                                          .expected_digest = {},
                                          .require_signature = false,
                                          .allow_downgrade = false,
                                          .allow_publisher_change = false,
                                          .trust = {}},
                      registered, diagnostics_))
      << Describe(diagnostics_);

  EXPECT_EQ(store->Open(Selection(registered.id, true), diagnostics_), nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
  diagnostics_.clear();
  EXPECT_EQ(store->Resolve(Selection("", true)), kClassic);
  EXPECT_NE(store->Open(Selection("", true), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_NE(store->Open(Selection(kEdge, true), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_EQ(
      store->Open(Selection("cat.example.theme.nowhere", true), diagnostics_),
      nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.library.unknown"))
      << Describe(diagnostics_);
}

}
}
