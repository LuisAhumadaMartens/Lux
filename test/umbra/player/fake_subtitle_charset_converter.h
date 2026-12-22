#ifndef TEST_UMBRA_PLAYER_FAKE_SUBTITLE_CHARSET_CONVERTER_H_
#define TEST_UMBRA_PLAYER_FAKE_SUBTITLE_CHARSET_CONVERTER_H_

#include <atomic>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "penumbra/interface/subtitle_charset.h"

namespace umbra::player::test {

class HiraganaSubtitleCharsetConverter final
    : public penumbra::SubtitleCharsetConverter {
 public:
  [[nodiscard]] std::optional<std::string> Decode(
      penumbra::SubtitleCharset charset,
      std::string_view bytes) const override {
    ++calls_;
    std::string output;
    for (size_t pos = 0; pos < bytes.size(); ++pos) {
      const auto lead = static_cast<unsigned char>(bytes[pos]);
      if (lead <= 0x7fU) {
        output.push_back(bytes[pos]);
        continue;
      }
      if (charset != penumbra::SubtitleCharset::kShiftJis || lead != 0x82U ||
          pos + 1U == bytes.size()) {
        return std::nullopt;
      }
      const auto trail = static_cast<unsigned char>(bytes[++pos]);
      if (trail < 0x9fU || trail > 0xf1U) {
        return std::nullopt;
      }
      const unsigned int scalar = 0x3041U + (trail - 0x9fU);
      output.push_back(static_cast<char>(0xe3U));
      output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3fU)));
      output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
    }
    return output;
  }

  [[nodiscard]] size_t CallCount() const { return calls_.load(); }

 private:
  mutable std::atomic<size_t> calls_{0};
};

}

#endif
