#ifndef LUX_THEME_TOOL_LOTTIE_IMPORT_H_
#define LUX_THEME_TOOL_LOTTIE_IMPORT_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace lux::theme_tool {

inline constexpr size_t kMaxLottieBytes = size_t{8} * 1024 * 1024;

struct LottieOptions {
  std::string slot;
  std::map<std::string, std::string> colours;
};

struct LottieImport {
  umbra::base::JsonValue animation;
  std::map<std::string, std::string> decorations;
  umbra::theme::ThemeFiles files;
};

bool ImportLottie(std::string_view source, std::string_view file_name,
                  const LottieOptions& options,
                  const umbra::theme::Contract& contract, LottieImport& result,
                  std::vector<umbra::theme::Diagnostic>& diagnostics);

}

#endif
