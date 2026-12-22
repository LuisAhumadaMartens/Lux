#include <emscripten/em_js.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {
namespace {

EM_JS(int, ConvertSubtitleWithTextDecoder,
      (int shift_jis, const char* input, size_t length, char* output,
       size_t capacity),
      {
        try {
          const decoder = new TextDecoder(shift_jis ? "shift_jis" : "gb18030",
                                          {fatal : true, ignoreBOM : true});
          const decoded = decoder.decode(HEAPU8.slice(input, input + length));
          const encoded = new TextEncoder().encode(decoded);
          if (encoded.length > capacity) {
            return -1;
          }
          HEAPU8.set(encoded, output);
          return encoded.length;
        } catch {
          return -1;
        }
      });

}

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset encoding,
                                                std::string_view bytes,
                                                std::span<char> output) {
  if (!std::in_range<int>(output.size())) {
    return std::nullopt;
  }
  const int used = ConvertSubtitleWithTextDecoder(
      encoding == SubtitleCharset::kShiftJis ? 1 : 0, bytes.data(),
      bytes.size(), output.data(), output.size());
  if (used < 0) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(used);
}

}
