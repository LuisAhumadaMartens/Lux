#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {
namespace {

constexpr std::uint32_t Gb18030Index(std::uint32_t b1, std::uint32_t b2,
                                     std::uint32_t b3, std::uint32_t b4) {
  return (((b1 - 0x81) * 10 + (b2 - 0x30)) * 126 + (b3 - 0x81)) * 10 +
         (b4 - 0x30);
}

constexpr std::uint32_t kGb18030LastBmp = Gb18030Index(0x84, 0x31, 0xa4, 0x39);
constexpr std::uint32_t kGb18030FirstSupplementary =
    Gb18030Index(0x90, 0x30, 0x81, 0x30);
constexpr std::uint32_t kGb18030LastSupplementary =
    Gb18030Index(0xe3, 0x32, 0x9a, 0x35);

bool IsDigit(unsigned char byte) { return byte >= 0x30 && byte <= 0x39; }

bool Gb18030FourByteSequencesAreAssigned(std::string_view bytes) {
  std::size_t i = 0;
  while (i < bytes.size()) {
    const auto b1 = static_cast<unsigned char>(bytes[i]);
    if (b1 < 0x81 || b1 > 0xfe || i + 1 >= bytes.size()) {
      ++i;
      continue;
    }
    const auto b2 = static_cast<unsigned char>(bytes[i + 1]);
    if (!IsDigit(b2)) {
      i += 2;
      continue;
    }
    if (i + 3 >= bytes.size()) {
      return false;
    }
    const auto b3 = static_cast<unsigned char>(bytes[i + 2]);
    const auto b4 = static_cast<unsigned char>(bytes[i + 3]);
    if (b3 < 0x81 || b3 > 0xfe || !IsDigit(b4)) {
      return false;
    }
    const std::uint32_t index = Gb18030Index(b1, b2, b3, b4);
    if (index > kGb18030LastBmp && (index < kGb18030FirstSupplementary ||
                                    index > kGb18030LastSupplementary)) {
      return false;
    }
    i += 4;
  }
  return true;
}

}

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset encoding,
                                                std::string_view bytes,
                                                std::span<char> output) {
  if (!std::in_range<int>(bytes.size()) || !std::in_range<int>(output.size())) {
    return std::nullopt;
  }
  if (encoding == SubtitleCharset::kGb18030 &&
      !Gb18030FourByteSequencesAreAssigned(bytes)) {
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
