#include "penumbra/desktop/system_fonts.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/system_fonts.h"

#ifdef __APPLE__
#include <utility>
#endif

namespace penumbra::desktop {
namespace {

class DirectoryFontProviderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* const test =
        ::testing::UnitTest::GetInstance()->current_test_info();
    root_ = std::filesystem::path(::testing::TempDir()) /
            (std::string("lux_fonts_") + test->name());
    std::filesystem::remove_all(root_);
    std::filesystem::create_directories(root_);
  }

  void TearDown() override { std::filesystem::remove_all(root_); }

  void Write(const std::filesystem::path& relative,
             std::string_view contents) const {
    std::filesystem::create_directories((root_ / relative).parent_path());
    std::ofstream(root_ / relative, std::ios::binary) << contents;
  }

  static std::string Contents(const SystemFont& font) {
    return {font.data.span().begin(), font.data.span().end()};
  }

  static std::vector<std::string> Names(const std::vector<SystemFont>& fonts) {
    std::vector<std::string> names;
    names.reserve(fonts.size());
    for (const SystemFont& font : fonts) {
      names.push_back(font.postscript_name.empty() ? Contents(font)
                                                   : font.postscript_name);
    }
    return names;
  }

  std::filesystem::path root_;
};

TEST_F(DirectoryFontProviderTest, ListsTheLanguageFontThenScriptFontsThenRest) {
  Write("opentype/noto/NotoSansCJK-Regular.ttc", "cjk");
  Write("truetype/noto/NotoSansArabic-Regular.ttf", "arabic");
  Write("Fonts/MalGun.ttf", "korean");
  const auto provider = CreateDirectoryFontProvider({root_});
  EXPECT_EQ(Names(provider->FindFallbackFonts(U'漢', "zh-Hant")),
            (std::vector<std::string>{
                "NotoSansCJKtc-Regular", "arabic", "NotoSansCJKjp-Regular",
                "NotoSansCJKkr-Regular", "NotoSansCJKsc-Regular", "korean"}));
  EXPECT_EQ(
      Names(provider->FindFallbackFonts(U'한', "ko")),
      (std::vector<std::string>{
          "NotoSansCJKkr-Regular", "korean", "arabic", "NotoSansCJKjp-Regular",
          "NotoSansCJKsc-Regular", "NotoSansCJKtc-Regular"}));
  EXPECT_EQ(Names(provider->FindFallbackFonts(U'ب', "")).front(), "arabic");
}

TEST_F(DirectoryFontProviderTest, AFileIsMappedOnceAndOutlivesTheProvider) {
  Write("dejavusans.ttf", "dejavu");
  auto provider = CreateDirectoryFontProvider({root_});
  const auto first = provider->FindFallbackFonts(U'a', "");
  const auto second = provider->FindFallbackFonts(U'b', "ja");
  ASSERT_EQ(first.size(), 1U);
  ASSERT_EQ(second.size(), 1U);
  EXPECT_EQ(first.front().data.data(), second.front().data.data());
  provider.reset();
  EXPECT_EQ(Contents(first.front()), "dejavu");
}

TEST_F(DirectoryFontProviderTest, MissingRootsAndEmptyFilesYieldNothing) {
  Write("dejavusans.ttf", "");
  Write("unknown.ttf", "unknown");
  const auto provider = CreateDirectoryFontProvider({root_ / "absent", root_});
  EXPECT_TRUE(provider->FindFallbackFonts(U'a', "").empty());
}

TEST_F(DirectoryFontProviderTest, AnEarlierRootWins) {
  Write("user/dejavusans.ttf", "user");
  Write("system/dejavusans.ttf", "system");
  const auto provider =
      CreateDirectoryFontProvider({root_ / "user", root_ / "system"});
  EXPECT_EQ(Names(provider->FindFallbackFonts(U'a', "")),
            (std::vector<std::string>{"user"}));
}

TEST_F(DirectoryFontProviderTest, ListsGenericFamilyFontsInOrder) {
  Write("truetype/dejavu/DejaVuSansMono.ttf", "dejavu mono");
  Write("Fonts/cour.ttf", "courier new");
  Write("truetype/liberation/LiberationSerif-Regular.ttf", "liberation serif");
  Write("truetype/dejavu/DejaVuSans.ttf", "dejavu sans");
  const auto provider = CreateDirectoryFontProvider({root_});
  EXPECT_EQ(Names(provider->FindGenericFonts(GenericFontFamily::kMonospace)),
            (std::vector<std::string>{"courier new", "dejavu mono"}));
  EXPECT_EQ(Names(provider->FindGenericFonts(GenericFontFamily::kSerif)),
            (std::vector<std::string>{"liberation serif"}));
  EXPECT_EQ(Names(provider->FindGenericFonts(GenericFontFamily::kSansSerif)),
            (std::vector<std::string>{"dejavu sans"}));
}

TEST_F(DirectoryFontProviderTest, ListsNoGenericFamilyFontWithoutOne) {
  Write("unknown.ttf", "unknown");
  const auto provider = CreateDirectoryFontProvider({root_});
  EXPECT_TRUE(
      provider->FindGenericFonts(GenericFontFamily::kMonospace).empty());
}

TEST(FontLanguageTest, ReadsBothTagStylesAndScripts) {
  EXPECT_EQ(ClassifyFontLanguage("ja"), FontLanguage::kJapanese);
  EXPECT_EQ(ClassifyFontLanguage("jpn"), FontLanguage::kJapanese);
  EXPECT_EQ(ClassifyFontLanguage("ko-KR"), FontLanguage::kKorean);
  EXPECT_EQ(ClassifyFontLanguage("zh"), FontLanguage::kSimplifiedChinese);
  EXPECT_EQ(ClassifyFontLanguage("chi"), FontLanguage::kSimplifiedChinese);
  EXPECT_EQ(ClassifyFontLanguage("zh-Hans-HK"),
            FontLanguage::kSimplifiedChinese);
  EXPECT_EQ(ClassifyFontLanguage("zh_TW"), FontLanguage::kTraditionalChinese);
  EXPECT_EQ(ClassifyFontLanguage("ZH-Hant"), FontLanguage::kTraditionalChinese);
  EXPECT_EQ(ClassifyFontLanguage("yue"), FontLanguage::kTraditionalChinese);
  EXPECT_EQ(ClassifyFontLanguage("ar"), FontLanguage::kOther);
  EXPECT_EQ(ClassifyFontLanguage(""), FontLanguage::kOther);
}

#ifdef __APPLE__
TEST(CoreTextFontProviderTest, FindsDrawableFontsForEachChineseJapaneseKorean) {
  const auto provider = CreateSystemFontProvider();
  const std::vector<std::pair<char32_t, std::string_view>> samples{
      {U'漢', "ja"}, {U'한', "ko"}, {U'汉', "zh-Hans"}, {U'漢', "zh-Hant"}};
  for (const auto& [code_point, language] : samples) {
    const auto fonts = provider->FindFallbackFonts(code_point, language);
    ASSERT_FALSE(fonts.empty()) << language;
    for (const SystemFont& font : fonts) {
      EXPECT_FALSE(font.data.empty()) << language;
      EXPECT_FALSE(font.postscript_name.empty()) << language;
    }
  }
}

TEST(CoreTextFontProviderTest, FindsADrawableFaceForEachGenericFamily) {
  const auto provider = CreateSystemFontProvider();
  for (const GenericFontFamily family :
       {GenericFontFamily::kMonospace, GenericFontFamily::kSerif,
        GenericFontFamily::kSansSerif}) {
    const auto fonts = provider->FindGenericFonts(family);
    ASSERT_FALSE(fonts.empty());
    for (const SystemFont& font : fonts) {
      EXPECT_FALSE(font.data.empty());
      EXPECT_FALSE(font.postscript_name.empty());
    }
  }
}

TEST(CoreTextFontProviderTest, ReturnsNothingForACodePointNoFontHas) {
  const auto provider = CreateSystemFontProvider();
  EXPECT_TRUE(provider->FindFallbackFonts(0x10FFFD, "ja").empty());
  EXPECT_TRUE(provider->FindFallbackFonts(0x110000, "").empty());
  EXPECT_TRUE(provider->FindFallbackFonts(0xD800, "").empty());
}
#endif

}
}
