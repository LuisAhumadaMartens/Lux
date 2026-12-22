#include "umbra/theme/folder.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <system_error>
#include <vector>

#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::Describe;
using testing_support::HasRule;
using testing_support::MinimalTheme;

class FolderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    root_ = std::filesystem::path(::testing::TempDir()) /
            (std::string("lux_theme_") + info->name());
    std::error_code error;
    std::filesystem::remove_all(root_, error);
    ASSERT_TRUE(std::filesystem::create_directories(root_, error));
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
  }

  void Write(const std::string& relative, const std::string& content) {
    const std::filesystem::path path = root_ / relative;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream stream(path, std::ios::binary);
    stream << content;
    ASSERT_TRUE(stream.good());
  }

  void WriteTheme(const ThemeFiles& files) {
    for (const auto& [path, content] : files) {
      Write(path, content);
    }
  }

  std::filesystem::path root_;
};

TEST_F(FolderTest, ReadsEveryFileUnderItsRelativePath) {
  const ThemeFiles files = MinimalTheme();
  WriteTheme(files);
  std::vector<Diagnostic> diagnostics;
  auto read = ReadFolder(root_, diagnostics);
  ASSERT_TRUE(read.has_value()) << Describe(diagnostics);
  EXPECT_EQ(*read, files);
}

TEST_F(FolderTest, AFolderPacksToTheSameBundleAsItsFiles) {
  const ThemeFiles files = MinimalTheme();
  WriteTheme(files);
  std::vector<Diagnostic> diagnostics;
  auto read = ReadFolder(root_, diagnostics);
  ASSERT_TRUE(read.has_value());
  EXPECT_EQ(PackBundle(*read, diagnostics), PackBundle(files, diagnostics));
}

TEST_F(FolderTest, AMissingFolderIsReported) {
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_ / "absent", diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.folder.missing"));
}

TEST_F(FolderTest, UpperCaseNamesAreRejected) {
  WriteTheme(MinimalTheme());
  Write("icons/Pause.svg", "x");
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.path.case"));
}

TEST_F(FolderTest, ForbiddenFilesAreRejected) {
  WriteTheme(MinimalTheme());
  Write("icons/play.png", "x");
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.file.raster"));
}

TEST_F(FolderTest, SymbolicLinksAreRejected) {
  WriteTheme(MinimalTheme());
  std::error_code error;
  std::filesystem::create_symlink(root_ / "LICENCE", root_ / "icons/link.svg",
                                  error);
  if (error) {
    GTEST_SKIP() << "symbolic links are unavailable here";
  }
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.path.symlink"));
}

TEST_F(FolderTest, RejectsALinkAsTheThemeRoot) {
  Write("theme/theme.json", "{}");
  const auto link = root_ / "link";
  std::error_code error;
  std::filesystem::create_directory_symlink(root_ / "theme", link, error);
  if (error) {
    GTEST_SKIP() << "symbolic links are unavailable here";
  }
  for (const auto& path : {link, link / "", link / "."}) {
    std::vector<Diagnostic> diagnostics;
    EXPECT_FALSE(ReadFolder(path, diagnostics).has_value());
    EXPECT_TRUE(HasRule(diagnostics, "theme.path.symlink"));
  }
}

TEST_F(FolderTest, AllowsOnlyTheFourDeclaredDirectories) {
  WriteTheme(MinimalTheme());
  std::filesystem::create_directories(root_ / "fonts");
  std::filesystem::create_directories(root_ / "decorations");
  std::vector<Diagnostic> diagnostics;
  EXPECT_TRUE(ReadFolder(root_, diagnostics).has_value());
  std::filesystem::create_directories(root_ / "icons/nested");
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.path.directory"));
}

TEST_F(FolderTest, AFullDiagnosticListPreservesTheValidationResult) {
  WriteTheme(MinimalTheme());
  std::vector<Diagnostic> diagnostics(kMaxDiagnostics);
  EXPECT_TRUE(ReadFolder(root_, diagnostics).has_value());
  Write("unknown.txt", "");
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
}

TEST_F(FolderTest, ALinkedFolderIsNotFollowed) {
  WriteTheme(MinimalTheme());
  const std::filesystem::path outside =
      root_.parent_path() / "lux_theme_outside";
  std::error_code error;
  std::filesystem::create_directories(outside, error);
  std::ofstream(outside / "secret.svg") << "x";
  std::filesystem::create_directory_symlink(outside, root_ / "decorations",
                                            error);
  if (error) {
    std::filesystem::remove_all(outside, error);
    GTEST_SKIP() << "symbolic links are unavailable here";
  }
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.path.symlink"));
  std::filesystem::remove_all(outside, error);
}

TEST_F(FolderTest, AnOversizedFileStopsTheRead) {
  WriteTheme(MinimalTheme());
  Write("icons/huge.svg", std::string(kMaxTotalBytes + kMaxFontBytes + 1, 'x'));
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.limit.size"));
}

TEST_F(FolderTest, TooManyFilesStopTheRead) {
  WriteTheme(MinimalTheme());
  for (size_t index = 0; index < kMaxFiles; ++index) {
    Write("icons/i" + std::to_string(index) + ".svg", "x");
  }
  std::vector<Diagnostic> diagnostics;
  EXPECT_FALSE(ReadFolder(root_, diagnostics).has_value());
  EXPECT_TRUE(HasRule(diagnostics, "theme.limit.files"));
}

}
}
