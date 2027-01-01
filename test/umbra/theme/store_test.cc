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

constexpr std::string_view kDaylight = "cat.lux.theme.daylight";
constexpr std::string_view kLaser = "cat.lux.theme.laser";

std::string ReadOfficial(std::string_view name) {
  std::ifstream file(std::string(LUX_OFFICIAL_THEMES) + "/" + std::string(name),
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

class ThemeStoreTest : public testing::Test {
 protected:
  ThemeStoreTest() {
    const std::string daylight = ReadOfficial("daylight.luxc");
    const std::string laser = ReadOfficial("laser.luxc");
    daylight_.assign(daylight.begin(), daylight.end());
    laser_.assign(laser.begin(), laser.end());
    built_in_ = {EmbeddedTheme{.id = kDaylight, .compiled = daylight_},
                 EmbeddedTheme{.id = kLaser, .compiled = laser_}};
  }

  static ThemeSelection Selection(std::string_view id, bool required = false) {
    return ThemeSelection{.id = id,
                          .options = {},
                          .palette = Palette::kSrgb,
                          .require_signature = required};
  }

  std::vector<std::uint8_t> daylight_;
  std::vector<std::uint8_t> laser_;
  std::vector<EmbeddedTheme> built_in_;
  std::vector<Diagnostic> diagnostics_;
};

TEST_F(ThemeStoreTest, AnEmbeddedStoreOpensTheThemesOfTheBuild) {
  const std::unique_ptr<ThemeStore> store = MakeEmbeddedThemeStore(built_in_);

  EXPECT_EQ(store->Resolve(Selection("")), kDaylight);
  EXPECT_EQ(store->Resolve(Selection(kLaser)), kLaser);
  EXPECT_NE(store->Open(Selection(""), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_NE(store->Open(Selection(kLaser, true), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_FALSE(store->NeedsSignature(kLaser));
  EXPECT_EQ(store->Open(Selection("cat.example.theme.nowhere"), diagnostics_),
            nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.library.unknown"))
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, AnEmbeddedStoreRegistersNothingAndSaysSo) {
  const std::unique_ptr<ThemeStore> store = MakeEmbeddedThemeStore(built_in_);
  const std::string bundle = ReadOfficial("daylight.lux");
  RegisteredTheme registered;

  EXPECT_FALSE(store->Registers());
  EXPECT_FALSE(
      store->Register(RegistrationRequest{.bundle = bundle,
                                          .expected_digest = {},
                                          .require_signature = false,
                                          .allow_downgrade = false,
                                          .allow_publisher_change = true},
                      registered, diagnostics_));
  EXPECT_TRUE(registered.id.empty());
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.unavailable"))
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, ABuildThatEmbedsAThemeTwiceOpensNothing) {
  built_in_.push_back(EmbeddedTheme{.id = kDaylight, .compiled = daylight_});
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
  const std::string bundle = ReadOfficial("comet.lux");
  RegisteredTheme registered;

  EXPECT_TRUE(store->Registers());
  ASSERT_TRUE(
      store->Register(RegistrationRequest{.bundle = bundle,
                                          .expected_digest = {},
                                          .require_signature = false,
                                          .allow_downgrade = false,
                                          .allow_publisher_change = false},
                      registered, diagnostics_))
      << Describe(diagnostics_);
  EXPECT_EQ(registered.id, "cat.lux.theme.comet");
  EXPECT_EQ(registered.version, "0.1.0");
  EXPECT_TRUE(store->NeedsSignature(registered.id));
  EXPECT_FALSE(store->NeedsSignature(kDaylight));
  EXPECT_NE(store->Open(Selection(registered.id), diagnostics_), nullptr)
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreTest, ARequiredSignatureSeesOnlyTheThemesOfTheBuild) {
  const std::unique_ptr<ThemeStore> store =
      MakeRuntimeThemeStore(built_in_, nullptr);
  const std::string bundle = ReadOfficial("comet.lux");
  RegisteredTheme registered;
  ASSERT_TRUE(
      store->Register(RegistrationRequest{.bundle = bundle,
                                          .expected_digest = {},
                                          .require_signature = false,
                                          .allow_downgrade = false,
                                          .allow_publisher_change = false},
                      registered, diagnostics_))
      << Describe(diagnostics_);

  EXPECT_EQ(store->Open(Selection(registered.id, true), diagnostics_), nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
  diagnostics_.clear();
  EXPECT_EQ(store->Resolve(Selection("", true)), kDaylight);
  EXPECT_NE(store->Open(Selection("", true), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_NE(store->Open(Selection(kLaser, true), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_EQ(
      store->Open(Selection("cat.example.theme.nowhere", true), diagnostics_),
      nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.library.unknown"))
      << Describe(diagnostics_);
}

}
}
