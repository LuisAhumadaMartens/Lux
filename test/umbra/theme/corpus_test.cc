#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using manifest_testing::Parse;
using manifest_testing::ReadText;

struct CorpusCase {
  std::string name;
  std::filesystem::path directory;
  std::vector<std::string> deleted;
  bool official = false;
  std::vector<std::string> expected;
};

std::string Line(const Diagnostic& diagnostic) {
  return std::string(diagnostic.severity == Severity::kError ? "error"
                                                             : "warning") +
         " " + diagnostic.rule + " " + diagnostic.file + " " +
         diagnostic.member;
}

std::string Text(const base::JsonValue& object, std::string_view key) {
  const base::JsonValue* value = object.Find(key);
  const auto* text =
      value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
  return text == nullptr ? std::string() : *text;
}

std::vector<CorpusCase> LoadCorpus() {
  std::vector<CorpusCase> cases;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(
           std::filesystem::path(LUX_THEME_CORPUS) / "cases", error)) {
    if (!entry.is_directory()) {
      continue;
    }
    const base::JsonValue expected =
        Parse(ReadText((entry.path() / "expected.json").string()));
    CorpusCase corpus_case;
    corpus_case.name = entry.path().filename().string();
    corpus_case.directory = entry.path();
    const base::JsonValue* official = expected.Find("official");
    corpus_case.official = official != nullptr &&
                           std::get_if<bool>(&official->value) != nullptr &&
                           std::get<bool>(official->value);
    const base::JsonValue* deleted = expected.Find("delete");
    const auto* paths =
        deleted == nullptr
            ? nullptr
            : std::get_if<base::JsonValue::Array>(&deleted->value);
    if (paths != nullptr) {
      for (const base::JsonValue& item : *paths) {
        if (const auto* path = std::get_if<std::string>(&item.value)) {
          corpus_case.deleted.push_back(*path);
        }
      }
    }
    const base::JsonValue* diagnostics = expected.Find("diagnostics");
    const auto* list =
        diagnostics == nullptr
            ? nullptr
            : std::get_if<base::JsonValue::Array>(&diagnostics->value);
    if (list != nullptr) {
      for (const base::JsonValue& item : *list) {
        corpus_case.expected.push_back(
            Text(item, "severity") + " " + Text(item, "rule") + " " +
            Text(item, "file") + " " + Text(item, "member"));
      }
    }
    std::ranges::sort(corpus_case.expected);
    cases.push_back(std::move(corpus_case));
  }
  std::ranges::sort(cases, {}, &CorpusCase::name);
  return cases;
}

std::filesystem::path Materialise(const CorpusCase& corpus_case) {
  const std::filesystem::path folder =
      std::filesystem::path(::testing::TempDir()) /
      (std::string("lux_theme_corpus_") +
       ::testing::UnitTest::GetInstance()->current_test_info()->name() + "_" +
       corpus_case.name);
  std::error_code error;
  std::filesystem::remove_all(folder, error);
  const auto options = std::filesystem::copy_options::recursive |
                       std::filesystem::copy_options::overwrite_existing;
  std::filesystem::copy(std::filesystem::path(LUX_THEME_CORPUS) / "base",
                        folder, options, error);
  const std::filesystem::path overlay = corpus_case.directory / "files";
  if (std::filesystem::exists(overlay)) {
    std::filesystem::copy(overlay, folder, options, error);
  }
  for (const std::string& path : corpus_case.deleted) {
    std::filesystem::remove(folder / path, error);
  }
  return folder;
}

std::vector<std::string> Check(const CorpusCase& corpus_case,
                               std::optional<ThemeFiles>& files) {
  std::vector<Diagnostic> diagnostics;
  const std::filesystem::path folder = Materialise(corpus_case);
  files = ReadFolder(folder, diagnostics);
  std::error_code error;
  std::filesystem::remove_all(folder, error);
  if (files.has_value()) {
    ValidationOptions options;
    options.official = corpus_case.official;
    static_cast<void>(
        ValidateTheme(*files, EmbeddedContract(), options, diagnostics));
  }
  std::vector<std::string> lines;
  for (const Diagnostic& diagnostic : diagnostics) {
    if (diagnostic.rule != "theme.icon.omitted") {
      lines.push_back(Line(diagnostic));
    }
  }
  std::ranges::sort(lines);
  return lines;
}

std::string Join(const std::vector<std::string>& lines) {
  std::string text;
  for (const std::string& line : lines) {
    text += "  " + line + "\n";
  }
  return text;
}

TEST(ThemeCorpus, HoldsValidAndInvalidCases) {
  const std::vector<CorpusCase> cases = LoadCorpus();
  const auto valid = static_cast<size_t>(std::ranges::count_if(
      cases, [](const CorpusCase& item) { return item.expected.empty(); }));
  EXPECT_GE(valid, 2U);
  EXPECT_GE(cases.size() - valid, 20U);
  EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(LUX_THEME_CORPUS) /
                                      "base" / "theme.json"));
}

TEST(ThemeCorpus, EveryCaseGivesItsExpectedDiagnostics) {
  for (const CorpusCase& corpus_case : LoadCorpus()) {
    std::optional<ThemeFiles> files;
    const std::vector<std::string> actual = Check(corpus_case, files);
    EXPECT_EQ(actual, corpus_case.expected) << corpus_case.name << "\nactual:\n"
                                            << Join(actual) << "expected:\n"
                                            << Join(corpus_case.expected);
  }
}

TEST(ThemeCorpus, EveryValidCaseSurvivesPackingAndUnpacking) {
  for (const CorpusCase& corpus_case : LoadCorpus()) {
    std::optional<ThemeFiles> files;
    if (!Check(corpus_case, files).empty() || !files.has_value()) {
      continue;
    }
    std::vector<Diagnostic> diagnostics;
    const std::optional<std::string> bundle = PackBundle(*files, diagnostics);
    ASSERT_TRUE(bundle.has_value()) << corpus_case.name;
    const std::optional<ThemeFiles> unpacked =
        UnpackBundle(*bundle, diagnostics);
    ASSERT_TRUE(unpacked.has_value()) << corpus_case.name;
    EXPECT_FALSE(HasErrors(diagnostics)) << corpus_case.name;
    std::vector<Diagnostic> again;
    EXPECT_TRUE(ValidateTheme(*unpacked, again)) << corpus_case.name;
    const std::optional<std::string> repacked = PackBundle(*unpacked, again);
    EXPECT_EQ(repacked, bundle) << corpus_case.name;
  }
}

}
}
