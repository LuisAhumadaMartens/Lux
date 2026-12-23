#ifndef UMBRA_THEME_TEST_CORPUS_SUPPORT_H_
#define UMBRA_THEME_TEST_CORPUS_SUPPORT_H_

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/manifest.h"

namespace umbra::theme::corpus_testing {

using manifest_testing::Parse;
using manifest_testing::ReadText;

struct CorpusCase {
  std::string name;
  std::filesystem::path directory;
  std::vector<std::string> deleted;
  bool official = false;
  std::vector<std::string> expected;
};

inline std::string Line(const Diagnostic& diagnostic) {
  return std::string(diagnostic.severity == Severity::kError ? "error"
                                                             : "warning") +
         " " + diagnostic.rule + " " + diagnostic.file + " " +
         diagnostic.member;
}

inline std::string Text(const base::JsonValue& object, std::string_view key) {
  const base::JsonValue* value = object.Find(key);
  const auto* text =
      value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
  return text == nullptr ? std::string() : *text;
}

inline std::vector<CorpusCase> LoadCorpus() {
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

inline std::filesystem::path Materialise(const CorpusCase& corpus_case) {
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

}

#endif
