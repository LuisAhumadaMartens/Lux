#ifndef UMBRA_PLAYER_INTERNAL_WEBVTT_CUE_STYLE_H_
#define UMBRA_PLAYER_INTERNAL_WEBVTT_CUE_STYLE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "umbra/player/text_track.h"
#include "umbra/player/webvtt_parser.h"

namespace umbra::player {

class WebVttCueStyleSheet {
 public:
  WebVttCueStyleSheet() = default;
  explicit WebVttCueStyleSheet(std::span<const WebVttStyle> styles);

  [[nodiscard]] bool empty() const { return rules_.empty(); }
  [[nodiscard]] std::size_t RuleCount() const { return rules_.size(); }
  void Apply(std::vector<StyledTextRun>& runs,
             std::span<const std::uint8_t> class_spans) const;

  enum class Tag : std::uint8_t {
    kAny,
    kBold,
    kItalic,
    kUnderline,
    kClass,
    kVoice,
    kLanguage
  };

  struct Declarations {
    std::optional<bool> bold;
    std::optional<bool> italic;
    std::optional<bool> underline;
    std::optional<std::uint32_t> foreground_argb;
    std::optional<std::uint32_t> background_argb;
  };

  struct Rule {
    Tag tag = Tag::kAny;
    std::vector<std::string> classes;
    std::optional<std::string> voice;
    std::optional<std::string> language;
    int specificity = 0;
    Declarations declarations;
  };

 private:
  std::vector<Rule> rules_;
};

}

#endif
