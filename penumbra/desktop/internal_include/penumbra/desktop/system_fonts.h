#ifndef PENUMBRA_DESKTOP_SYSTEM_FONTS_H_
#define PENUMBRA_DESKTOP_SYSTEM_FONTS_H_

#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"

namespace penumbra::desktop {

enum class FontLanguage {
  kOther,
  kJapanese,
  kKorean,
  kSimplifiedChinese,
  kTraditionalChinese,
};

[[nodiscard]] FontLanguage ClassifyFontLanguage(std::string_view tag);

class FontFileCache {
 public:
  [[nodiscard]] std::optional<SharedBytes> Open(
      const std::filesystem::path& path);

 private:
  std::mutex mutex_;
  std::map<std::filesystem::path, std::optional<SharedBytes>> files_;
};

[[nodiscard]] std::shared_ptr<const SystemFontProvider>
CreateDirectoryFontProvider(std::vector<std::filesystem::path> roots);

[[nodiscard]] std::shared_ptr<const SystemFontProvider>
CreateSystemFontProvider();

}

#endif
