#ifndef LUX_CLI_LIVE_EVIDENCE_H_
#define LUX_CLI_LIVE_EVIDENCE_H_

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"

namespace lux::cli {

inline constexpr std::array<std::string_view, 4> kLiveWarningContext = {
    "policy", "position_ms", "window_start_ms", "destination_ms"};

[[nodiscard]] inline std::int64_t EvidenceMicroseconds(double seconds) {
  return std::llround(seconds * 1e6);
}

inline void AppendEvidenceText(std::string& line, std::string_view text) {
  constexpr std::string_view kHex = "0123456789abcdef";
  line.push_back('"');
  for (const char character : text) {
    const auto byte = static_cast<unsigned char>(character);
    if (character == '"' || character == '\\') {
      line.push_back('\\');
      line.push_back(character);
    } else if (byte < 0x20) {
      line += "\\u00";
      line.push_back(kHex.at(byte >> 4));
      line.push_back(kHex.at(byte & 0x0f));
    } else {
      line.push_back(character);
    }
  }
  line.push_back('"');
}

inline void AppendEvidenceInteger(std::string& line, std::string_view name,
                                  std::int64_t value) {
  line += ",\"";
  line += name;
  line += "\":";
  line += std::to_string(value);
}

inline void AppendEvidenceBool(std::string& line, std::string_view name,
                               bool value) {
  line += ",\"";
  line += name;
  line += "\":";
  line += value ? "true" : "false";
}

template <typename Player>
[[nodiscard]] bool IsLivePresentation(const Player& player) {
  const double duration = player.duration();
  return std::isinf(duration) && duration > 0.0;
}

template <typename Player>
[[nodiscard]] std::string FormatLiveEvidence(const Player& player,
                                             std::string_view trigger,
                                             std::int64_t elapsed_ms) {
  std::string line = R"({"kind":"live","trigger":)";
  AppendEvidenceText(line, trigger);
  AppendEvidenceInteger(line, "elapsed_ms", elapsed_ms);
  AppendEvidenceInteger(line, "current_time_us",
                        EvidenceMicroseconds(player.current_time()));
  const auto seekable = player.seekable();
  if (seekable.length() > 0) {
    AppendEvidenceInteger(line, "seekable_start_us",
                          EvidenceMicroseconds(seekable.start(0)));
    AppendEvidenceInteger(
        line, "seekable_end_us",
        EvidenceMicroseconds(seekable.end(seekable.length() - 1)));
  }
  if (const std::optional<double> latency = player.live_latency()) {
    AppendEvidenceInteger(line, "live_latency_us",
                          EvidenceMicroseconds(*latency));
  }
  if (const std::optional<double> target = player.target_latency()) {
    AppendEvidenceInteger(line, "target_latency_us",
                          EvidenceMicroseconds(*target));
  }
  AppendEvidenceBool(line, "at_live_edge", player.is_at_live_edge());
  AppendEvidenceBool(line, "paused", player.paused());
  line.push_back('}');
  return line;
}

[[nodiscard]] inline std::string FormatThemeEvidence(std::string_view theme,
                                                     std::string_view layout) {
  std::string line = R"({"kind":"theme","theme":)";
  AppendEvidenceText(line, theme);
  line += R"(,"layout":)";
  AppendEvidenceText(line, layout);
  line.push_back('}');
  return line;
}

[[nodiscard]] inline std::string FormatPaletteEvidence(
    std::string_view palette) {
  std::string line = R"({"kind":"palette","palette":)";
  AppendEvidenceText(line, palette);
  line.push_back('}');
  return line;
}

[[nodiscard]] inline std::string FormatWarningEvidence(
    const umbra::base::ErrorDetail& detail, std::int64_t elapsed_ms) {
  std::string line = R"({"kind":"warning")";
  AppendEvidenceInteger(line, "elapsed_ms", elapsed_ms);
  AppendEvidenceInteger(line, "code", static_cast<std::int64_t>(detail.code));
  if (const umbra::base::ErrorCatalogueEntry* entry =
          umbra::base::FindError(detail.code)) {
    line += R"(,"name":)";
    AppendEvidenceText(line, entry->name);
  }
  if (detail.code == umbra::base::ErrorCode::kLiveBehindWindow) {
    for (const std::string_view key : kLiveWarningContext) {
      const auto found = detail.context.find(std::string(key));
      if (found != detail.context.end()) {
        line += ",\"";
        line += key;
        line += "\":";
        AppendEvidenceText(line, found->second);
      }
    }
  }
  line.push_back('}');
  return line;
}

}

#endif
