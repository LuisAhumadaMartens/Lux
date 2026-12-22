#include <CoreFoundation/CFBase.h>
#include <CoreFoundation/CFString.h>
#include <CoreFoundation/CFStringEncodingExt.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra::internal {

std::optional<std::size_t> ConvertSubtitleBytes(SubtitleCharset encoding,
                                                std::string_view bytes,
                                                std::span<char> output) {
  if (!std::in_range<CFIndex>(bytes.size()) ||
      !std::in_range<CFIndex>(output.size())) {
    return std::nullopt;
  }
  const CFStringEncoding charset = encoding == SubtitleCharset::kShiftJis
                                       ? kCFStringEncodingDOSJapanese
                                       : kCFStringEncodingGB_18030_2000;
  const CFStringRef decoded = CFStringCreateWithBytes(
      kCFAllocatorDefault, reinterpret_cast<const unsigned char*>(bytes.data()),
      static_cast<CFIndex>(bytes.size()), charset, 0);
  if (decoded == nullptr) {
    return std::nullopt;
  }
  const CFIndex length = CFStringGetLength(decoded);
  CFIndex used = 0;
  const CFIndex converted =
      CFStringGetBytes(decoded, CFRangeMake(0, length), kCFStringEncodingUTF8,
                       0, 0, reinterpret_cast<unsigned char*>(output.data()),
                       static_cast<CFIndex>(output.size()), &used);
  CFRelease(decoded);
  if (converted != length) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(used);
}

}
