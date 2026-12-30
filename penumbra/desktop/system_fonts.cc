#include "penumbra/desktop/system_fonts.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/str_split.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"

#ifdef _WIN32
#include <fstream>
#include <ios>
#else
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/fcntl.h>
#else
#include <SDL3/SDL_stdinc.h>
#include <fcntl.h>

#include <iterator>
#include <ranges>
#endif
#endif

namespace penumbra::desktop {
namespace {

constexpr std::uintmax_t kMaxFontFileBytes = std::uintmax_t{256} << 20;
constexpr std::size_t kMaxScannedEntries = 50000;
constexpr int kMaxScanDepth = 6;

std::optional<SharedBytes> MapFontFile(const std::filesystem::path& path) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error) || error) {
    return std::nullopt;
  }
#ifdef _WIN32
  const std::uintmax_t size = std::filesystem::file_size(path, error);
  if (error || size == 0 || size > kMaxFontFileBytes) {
    return std::nullopt;
  }
  const auto length = static_cast<std::size_t>(size);
  std::ifstream input(path, std::ios::binary);
  std::vector<std::uint8_t> bytes(length);
  if (!input.read(reinterpret_cast<char*>(bytes.data()),
                  static_cast<std::streamsize>(length))) {
    return std::nullopt;
  }
  return SharedBytes::Adopt(std::move(bytes));
#else
  const int file = std::invoke(::open, path.c_str(), O_RDONLY | O_CLOEXEC);
  if (file < 0) {
    return std::nullopt;
  }
  struct stat status{};
  const bool readable = ::fstat(file, &status) == 0 &&
                        S_ISREG(status.st_mode) && status.st_size > 0 &&
                        std::cmp_less_equal(status.st_size, kMaxFontFileBytes);
  const std::size_t length =
      readable ? static_cast<std::size_t>(status.st_size) : 0;
  void* const address =
      readable ? ::mmap(nullptr, length, PROT_READ, MAP_PRIVATE, file, 0)
               : MAP_FAILED;
  static_cast<void>(::close(file));
  if (address == MAP_FAILED) {
    return std::nullopt;
  }
  const std::shared_ptr<void> mapping(address, [length](void* data) {
    static_cast<void>(::munmap(data, length));
  });
  return SharedBytes::Wrap(mapping,
                           {static_cast<const std::uint8_t*>(address), length});
#endif
}

struct KnownFont {
  std::string_view file;
  std::string_view postscript_name;
  FontLanguage language;
};

constexpr std::array kKnownFonts = std::to_array<KnownFont>({
    {.file = "notosanscjk-regular.ttc",
     .postscript_name = "NotoSansCJKjp-Regular",
     .language = FontLanguage::kJapanese},
    {.file = "notosanscjk-regular.ttc",
     .postscript_name = "NotoSansCJKkr-Regular",
     .language = FontLanguage::kKorean},
    {.file = "notosanscjk-regular.ttc",
     .postscript_name = "NotoSansCJKsc-Regular",
     .language = FontLanguage::kSimplifiedChinese},
    {.file = "notosanscjk-regular.ttc",
     .postscript_name = "NotoSansCJKtc-Regular",
     .language = FontLanguage::kTraditionalChinese},
    {.file = "yugothm.ttc",
     .postscript_name = "",
     .language = FontLanguage::kJapanese},
    {.file = "msgothic.ttc",
     .postscript_name = "",
     .language = FontLanguage::kJapanese},
    {.file = "malgun.ttf",
     .postscript_name = "",
     .language = FontLanguage::kKorean},
    {.file = "msyh.ttc",
     .postscript_name = "",
     .language = FontLanguage::kSimplifiedChinese},
    {.file = "simsun.ttc",
     .postscript_name = "",
     .language = FontLanguage::kSimplifiedChinese},
    {.file = "msjh.ttc",
     .postscript_name = "",
     .language = FontLanguage::kTraditionalChinese},
    {.file = "mingliu.ttc",
     .postscript_name = "",
     .language = FontLanguage::kTraditionalChinese},
    {.file = "droidsansfallbackfull.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "droidsansfallback.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosansarabic-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosanshebrew-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosansthai-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosansdevanagari-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosansbengali-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosanstamil-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "notosanssymbols2-regular.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "segoeui.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "leelawui.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "nirmala.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "nirmala.ttc",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "seguisym.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
    {.file = "dejavusans.ttf",
     .postscript_name = "",
     .language = FontLanguage::kOther},
});

struct GenericFont {
  std::string_view file;
  GenericFontFamily family;
};

constexpr std::array kGenericFonts = std::to_array<GenericFont>({
    {.file = "cour.ttf", .family = GenericFontFamily::kMonospace},
    {.file = "liberationmono-regular.ttf",
     .family = GenericFontFamily::kMonospace},
    {.file = "dejavusansmono.ttf", .family = GenericFontFamily::kMonospace},
    {.file = "notosansmono-regular.ttf",
     .family = GenericFontFamily::kMonospace},
    {.file = "times.ttf", .family = GenericFontFamily::kSerif},
    {.file = "liberationserif-regular.ttf",
     .family = GenericFontFamily::kSerif},
    {.file = "dejavuserif.ttf", .family = GenericFontFamily::kSerif},
    {.file = "notoserif-regular.ttf", .family = GenericFontFamily::kSerif},
    {.file = "arial.ttf", .family = GenericFontFamily::kSansSerif},
    {.file = "liberationsans-regular.ttf",
     .family = GenericFontFamily::kSansSerif},
    {.file = "dejavusans.ttf", .family = GenericFontFamily::kSansSerif},
    {.file = "notosans-regular.ttf", .family = GenericFontFamily::kSansSerif},
});

int Rank(FontLanguage font, FontLanguage requested) {
  if (font == requested) {
    return font == FontLanguage::kOther ? 0 : -1;
  }
  return font == FontLanguage::kOther ? 0 : 1;
}

#ifdef _WIN32
std::optional<std::filesystem::path> WideEnvironment(const wchar_t* name) {
  wchar_t* value = nullptr;
  std::size_t length = 0;
  if (_wdupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return std::nullopt;
  }
  const std::unique_ptr<wchar_t, decltype(&std::free)> owned(value, &std::free);
  return std::filesystem::path(owned.get());
}
#endif

#if !defined(_WIN32) && !defined(__APPLE__)
std::optional<std::string> EnvironmentValue(std::string_view name) {
  const std::unique_ptr<char*, decltype(&SDL_free)> variables(
      SDL_GetEnvironmentVariables(SDL_GetEnvironment()), &SDL_free);
  if (variables == nullptr) {
    return std::nullopt;
  }
  for (const char* const variable :
       std::ranges::subrange(variables.get(), std::unreachable_sentinel)) {
    if (variable == nullptr) {
      break;
    }
    const std::string_view entry(variable);
    if (entry.size() > name.size() && entry.starts_with(name) &&
        entry[name.size()] == '=') {
      return std::string(entry.substr(name.size() + 1));
    }
  }
  return std::nullopt;
}
#endif

class DirectoryFontProvider final : public SystemFontProvider {
 public:
  explicit DirectoryFontProvider(std::vector<std::filesystem::path> roots)
      : roots_(std::move(roots)) {}

  [[nodiscard]] std::vector<SystemFont> FindFallbackFonts(
      char32_t code_point, std::string_view language) const override {
    static_cast<void>(code_point);
    std::call_once(scanned_, [this] { Scan(); });
    const FontLanguage requested = ClassifyFontLanguage(language);
    std::vector<KnownFont> order(kKnownFonts.begin(), kKnownFonts.end());
    std::ranges::stable_sort(order, {}, [requested](const KnownFont& font) {
      return Rank(font.language, requested);
    });
    std::vector<SystemFont> fonts;
    for (const KnownFont& known : order) {
      const auto found = paths_.find(known.file);
      if (found == paths_.end()) {
        continue;
      }
      auto data = files_.Open(found->second);
      if (data.has_value()) {
        fonts.push_back(
            {.data = *std::move(data),
             .face_index = 0,
             .postscript_name = std::string(known.postscript_name)});
      }
    }
    return fonts;
  }

  [[nodiscard]] std::vector<SystemFont> FindGenericFonts(
      GenericFontFamily family) const override {
    std::call_once(scanned_, [this] { Scan(); });
    std::vector<SystemFont> fonts;
    for (const GenericFont& generic : kGenericFonts) {
      if (generic.family != family) {
        continue;
      }
      const auto found = paths_.find(generic.file);
      if (found == paths_.end()) {
        continue;
      }
      auto data = files_.Open(found->second);
      if (data.has_value()) {
        fonts.push_back(
            {.data = *std::move(data), .face_index = 0, .postscript_name = {}});
      }
    }
    return fonts;
  }

 private:
  void Scan() const {
    std::size_t scanned = 0;
    for (const std::filesystem::path& root : roots_) {
      std::error_code error;
      std::filesystem::recursive_directory_iterator entry(
          root, std::filesystem::directory_options::skip_permission_denied,
          error);
      const std::filesystem::recursive_directory_iterator end;
      while (!error && entry != end && scanned < kMaxScannedEntries) {
        ++scanned;
        if (entry.depth() >= kMaxScanDepth) {
          entry.disable_recursion_pending();
        }
        const std::u8string name = entry->path().filename().u8string();
        paths_.try_emplace(
            absl::AsciiStrToLower(std::string_view(
                reinterpret_cast<const char*>(name.data()), name.size())),
            entry->path());
        entry.increment(error);
      }
    }
  }

  std::vector<std::filesystem::path> roots_;
  mutable std::once_flag scanned_;
  mutable std::map<std::string, std::filesystem::path, std::less<>> paths_;
  mutable FontFileCache files_;
};

}

FontLanguage ClassifyFontLanguage(std::string_view tag) {
  const std::string lower = absl::AsciiStrToLower(tag);
  const std::vector<std::string_view> subtags =
      absl::StrSplit(lower, absl::ByAnyChar("-_"));
  const std::string_view primary = subtags.front();
  if (primary == "ja" || primary == "jpn") {
    return FontLanguage::kJapanese;
  }
  if (primary == "ko" || primary == "kor") {
    return FontLanguage::kKorean;
  }
  const bool cantonese = primary == "yue";
  if (!cantonese && primary != "zh" && primary != "zho" && primary != "chi" &&
      primary != "cmn") {
    return FontLanguage::kOther;
  }
  const auto has = [&subtags](std::string_view wanted) {
    return std::ranges::find(subtags, wanted) != subtags.end();
  };
  if (has("hans")) {
    return FontLanguage::kSimplifiedChinese;
  }
  if (cantonese || has("hant") || has("tw") || has("hk") || has("mo")) {
    return FontLanguage::kTraditionalChinese;
  }
  return FontLanguage::kSimplifiedChinese;
}

std::optional<SharedBytes> FontFileCache::Open(
    const std::filesystem::path& path) {
  const std::scoped_lock lock(mutex_);
  const auto found = files_.find(path);
  if (found != files_.end()) {
    return found->second;
  }
  return files_.emplace(path, MapFontFile(path)).first->second;
}

std::shared_ptr<const SystemFontProvider> CreateDirectoryFontProvider(
    std::vector<std::filesystem::path> roots) {
  return std::make_shared<const DirectoryFontProvider>(std::move(roots));
}

#ifndef __APPLE__
std::shared_ptr<const SystemFontProvider> CreateSystemFontProvider() {
  std::vector<std::filesystem::path> roots;
#ifdef _WIN32
  if (const auto local = WideEnvironment(L"LOCALAPPDATA"); local.has_value()) {
    roots.push_back(*local / "Microsoft" / "Windows" / "Fonts");
  }
  if (const auto windows = WideEnvironment(L"WINDIR"); windows.has_value()) {
    roots.push_back(*windows / "Fonts");
  }
#else
  if (const auto data = EnvironmentValue("XDG_DATA_HOME");
      data.has_value() && !data->empty()) {
    roots.push_back(std::filesystem::path(*data) / "fonts");
  }
  if (const auto home = EnvironmentValue("HOME"); home.has_value()) {
    roots.push_back(std::filesystem::path(*home) / ".local/share/fonts");
  }
  roots.emplace_back("/usr/local/share/fonts");
  roots.emplace_back("/usr/share/fonts");
#endif
  return CreateDirectoryFontProvider(std::move(roots));
}
#endif

}
