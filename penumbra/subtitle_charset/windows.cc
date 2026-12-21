#include <windows.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset encoding,
                                                std::string_view bytes,
                                                std::span<char> output) {
  if (!std::in_range<int>(bytes.size()) || !std::in_range<int>(output.size())) {
    return std::nullopt;
  }
  const UINT code_page = encoding == SubtitleCharset::kShiftJis ? 932 : 54936;
  const int byte_count = static_cast<int>(bytes.size());
  const int length = MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS,
                                         bytes.data(), byte_count, nullptr, 0);
  if (length == 0) {
    return std::nullopt;
  }
  std::wstring decoded(static_cast<std::size_t>(length), L'\0');
  if (MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, bytes.data(),
                          byte_count, decoded.data(), length) != length) {
    return std::nullopt;
  }
  const int used = WideCharToMultiByte(
      CP_UTF8, WC_ERR_INVALID_CHARS, decoded.data(), length, output.data(),
      static_cast<int>(output.size()), nullptr, nullptr);
  if (used == 0) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(used);
}

}
