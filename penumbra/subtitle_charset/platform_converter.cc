#include "penumbra/subtitle_charset/platform_converter.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "native_converter.h"
#include "penumbra/interface/subtitle_charset.h"

namespace penumbra {
namespace {

bool Between(unsigned char byte, unsigned char first, unsigned char last) {
  return byte >= first && byte <= last;
}

std::size_t SequenceLength(SubtitleCharset encoding, std::string_view bytes) {
  const auto lead = static_cast<unsigned char>(bytes.front());
  if (lead <= 0x7f) {
    return 1;
  }
  if (encoding == SubtitleCharset::kShiftJis && Between(lead, 0xa1, 0xdf)) {
    return 1;
  }
  if (bytes.size() < 2) {
    return 0;
  }
  const auto trail = static_cast<unsigned char>(bytes[1]);
  if (encoding == SubtitleCharset::kShiftJis) {
    return (Between(lead, 0x81, 0x9f) || Between(lead, 0xe0, 0xfc)) &&
                   Between(trail, 0x40, 0xfc) && trail != 0x7f
               ? 2
               : 0;
  }
  if (!Between(lead, 0x81, 0xfe)) {
    return 0;
  }
  if (Between(trail, 0x40, 0xfe) && trail != 0x7f) {
    return 2;
  }
  return bytes.size() >= 4 && Between(trail, '0', '9') &&
                 Between(static_cast<unsigned char>(bytes[2]), 0x81, 0xfe) &&
                 Between(static_cast<unsigned char>(bytes[3]), '0', '9')
             ? 4
             : 0;
}

class PlatformSubtitleCharsetConverter final : public SubtitleCharsetConverter {
 public:
  [[nodiscard]] std::optional<std::string> Decode(
      SubtitleCharset charset, std::string_view bytes) const override {
    if (bytes.empty()) {
      return std::string{};
    }
    std::string output;
    if (bytes.size() > output.max_size() / 3) {
      return std::nullopt;
    }
    std::size_t capacity = 0;
    for (std::string_view rest = bytes; !rest.empty();) {
      const std::size_t length = SequenceLength(charset, rest);
      if (length == 0) {
        return std::nullopt;
      }
      if (length == 1) {
        capacity += static_cast<unsigned char>(rest.front()) <= 0x7f ? 1 : 3;
      } else {
        capacity += 4;
      }
      rest.remove_prefix(length);
    }
    output.resize(capacity);
    const auto used = internal::ConvertSubtitleBytes(charset, bytes, output);
    if (!used || *used > capacity) {
      return std::nullopt;
    }
    output.resize(*used);
    return output;
  }
};

}

std::shared_ptr<const SubtitleCharsetConverter>
CreatePlatformSubtitleCharsetConverter() {
  return std::make_shared<const PlatformSubtitleCharsetConverter>();
}

}
