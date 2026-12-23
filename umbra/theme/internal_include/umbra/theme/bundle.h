#ifndef UMBRA_THEME_BUNDLE_H_
#define UMBRA_THEME_BUNDLE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

[[nodiscard]] bool NormaliseSvgFiles(ThemeFiles& files,
                                     std::vector<Diagnostic>& diagnostics);

[[nodiscard]] std::optional<std::string> PackBundle(
    const ThemeFiles& files, std::vector<Diagnostic>& diagnostics);

[[nodiscard]] std::optional<ThemeFiles> UnpackBundle(
    std::string_view bundle, std::vector<Diagnostic>& diagnostics);

[[nodiscard]] absl::StatusOr<std::string> BundleDigest(
    penumbra::CryptoProvider& provider, std::string_view bundle);

}

#endif
