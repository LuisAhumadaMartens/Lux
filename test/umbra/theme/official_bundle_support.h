#ifndef UMBRA_THEME_TEST_OFFICIAL_BUNDLE_SUPPORT_H_
#define UMBRA_THEME_TEST_OFFICIAL_BUNDLE_SUPPORT_H_

#include <cstddef>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme::testing_support {

inline constexpr std::string_view kOfficialClassic = "cat.lux.theme.classic";

inline std::string ReadOfficial(std::string_view name) {
  std::ifstream file(std::string(LUX_OFFICIAL_THEMES) + "/" + std::string(name),
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

inline void Replace(std::string& text, std::string_view from,
                    std::string_view to, std::size_t start = 0) {
  const std::size_t found = text.find(from, start);
  ASSERT_NE(found, std::string::npos) << from;
  text.replace(found, from.size(), to);
}

inline ThemeFiles ClassicFiles() {
  std::vector<Diagnostic> diagnostics;
  const std::optional<ThemeFiles> files =
      UnpackBundle(ReadOfficial("classic.lux"), diagnostics);
  EXPECT_TRUE(files.has_value()) << Describe(diagnostics);
  return files.value_or(ThemeFiles{});
}

inline std::string Pack(const ThemeFiles& files) {
  std::vector<Diagnostic> diagnostics;
  const std::optional<std::string> bundle = PackBundle(files, diagnostics);
  EXPECT_TRUE(bundle.has_value()) << Describe(diagnostics);
  return bundle.value_or(std::string());
}

inline ThemeFiles Files(std::string_view id, std::string_view version) {
  ThemeFiles files = ClassicFiles();
  Replace(files["theme.json"], kOfficialClassic, id);
  Replace(files["theme.json"], R"("version":"1.0.0")",
          R"("version":")" + std::string(version) + "\"");
  return files;
}

inline std::string Bundle(std::string_view id, std::string_view version) {
  return Pack(Files(id, version));
}

}

#endif
