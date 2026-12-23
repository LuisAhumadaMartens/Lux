#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/contract.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/theme_files.h"

namespace {

constexpr std::array<std::string_view, 3> kPaths = {
    "theme.json", "tokens/base.tokens.json", "icons/play.svg"};

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  umbra::theme::ThemeFiles files;
  files["LICENCE"] = "Licensed for the fuzz target.\n";
  size_t start = 0;
  for (const std::string_view path : kPaths) {
    const size_t end = input.find('\0', start);
    const size_t stop = end == std::string_view::npos ? input.size() : end;
    files[std::string(path)] = std::string(input.substr(start, stop - start));
    start = stop < input.size() ? stop + 1 : input.size();
  }
  for (const bool official : {false, true}) {
    umbra::theme::ValidationOptions options;
    options.official = official;
    std::vector<umbra::theme::Diagnostic> diagnostics;
    const bool valid = umbra::theme::ValidateTheme(
        files, umbra::theme::EmbeddedContract(), options, diagnostics);
    if (valid == umbra::theme::HasErrors(diagnostics) ||
        diagnostics.size() > umbra::theme::kMaxDiagnostics + 1) {
      std::abort();
    }
  }
  return 0;
}
