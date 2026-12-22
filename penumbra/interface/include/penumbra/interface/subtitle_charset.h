#ifndef PENUMBRA_INTERFACE_SUBTITLE_CHARSET_H_
#define PENUMBRA_INTERFACE_SUBTITLE_CHARSET_H_

#include <optional>
#include <string>
#include <string_view>

namespace penumbra {

enum class SubtitleCharset { kShiftJis, kGb18030 };

class SubtitleCharsetConverter {
 public:
  virtual ~SubtitleCharsetConverter() = default;
  [[nodiscard]] virtual std::optional<std::string> Decode(
      SubtitleCharset charset, std::string_view bytes) const = 0;
};

}

#endif
