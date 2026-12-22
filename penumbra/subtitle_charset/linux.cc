#include <iconv.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset encoding,
                                                std::string_view bytes,
                                                std::span<char> output) {
  const char* charset =
      encoding == SubtitleCharset::kShiftJis ? "CP932" : "GB18030";
  auto* const converter = iconv_open("UTF-8", charset);
  if (reinterpret_cast<std::intptr_t>(converter) == -1) {
    return std::nullopt;
  }
  std::string input(bytes);
  struct Cursor {
    char* data;
    std::size_t remaining;
  };
  Cursor source{.data = input.data(), .remaining = input.size()};
  Cursor destination{.data = output.data(), .remaining = output.size()};
  const auto status = iconv(converter, &source.data, &source.remaining,
                            &destination.data, &destination.remaining);
  iconv_close(converter);
  if (status != 0 || source.remaining != 0) {
    return std::nullopt;
  }
  return output.size() - destination.remaining;
}

}
