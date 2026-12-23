#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "corpus_support.h"
#include "gtest/gtest.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using corpus_testing::CorpusCase;
using corpus_testing::Line;
using corpus_testing::LoadCorpus;
using corpus_testing::Materialise;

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

TEST(ThemeCorpus, TheRuntimeResolverAcceptsExactlyTheValidCases) {
  for (const CorpusCase& corpus_case : LoadCorpus()) {
    if (corpus_case.official) {
      continue;
    }
    std::vector<Diagnostic> diagnostics;
    const std::filesystem::path folder = Materialise(corpus_case);
    std::optional<ThemeFiles> files = ReadFolder(folder, diagnostics);
    std::error_code error;
    std::filesystem::remove_all(folder, error);
    std::unique_ptr<ThemeResolver> resolver;
    if (files.has_value()) {
      resolver = ThemeResolver::Create(*std::move(files), EmbeddedContract(),
                                       diagnostics);
    }
    EXPECT_EQ(resolver != nullptr, corpus_case.expected.empty())
        << corpus_case.name;
    std::vector<std::string> actual;
    for (const Diagnostic& diagnostic : diagnostics) {
      if (diagnostic.rule != "theme.icon.omitted") {
        actual.push_back(Line(diagnostic));
      }
    }
    for (const std::string& expected : corpus_case.expected) {
      EXPECT_NE(std::ranges::find(actual, expected), actual.end())
          << corpus_case.name << " lacks " << expected << "\nactual:\n"
          << Join(actual);
    }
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
