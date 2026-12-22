#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "umbra/theme/bundle.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/theme_files.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view bundle(reinterpret_cast<const char*>(data), size);
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const auto files = umbra::theme::UnpackBundle(bundle, diagnostics);
  if (files.has_value()) {
    std::vector<umbra::theme::Diagnostic> repack;
    static_cast<void>(umbra::theme::PackBundle(*files, repack));
    std::vector<umbra::theme::Diagnostic> manifest;
    static_cast<void>(umbra::theme::ValidateTheme(*files, manifest));
  }
  return 0;
}
