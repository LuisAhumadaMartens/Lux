#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

constexpr std::string_view kMissing = "–";

std::string OneDecimal(std::optional<double> value) {
  return value.has_value() && std::isfinite(*value) ? StatisticsDecimal(*value)
                                                    : std::string(kMissing);
}

std::string Trimmed(double value) {
  return absl::StrCat(std::round(value * 100) / 100);
}

std::string WithUnit(const std::string& value, std::string_view unit) {
  return value == kMissing ? value : absl::StrCat(value, " ", unit);
}

std::string Grouped(std::uint64_t value, Locale locale) {
  const bool comma = locale != Locale::kSpanish && locale != Locale::kRussian &&
                     locale != Locale::kCatalan;
  std::string_view mark = locale == Locale::kRussian ? "\u00A0" : ".";
  if (comma) {
    mark = ",";
  }
  const std::uint64_t first_grouped =
      locale == Locale::kSpanish || locale == Locale::kRussian ? 10'000 : 1'000;
  std::string digits = absl::StrCat(value);
  if (value < first_grouped) {
    return digits;
  }
  for (std::size_t end = digits.size(); end > 3; end -= 3) {
    digits.insert(end - 3, mark);
  }
  return digits;
}

std::string JoinPresent(const std::string& first, const std::string& second) {
  if (first.empty() || second.empty()) {
    return first.empty() ? second : first;
  }
  return absl::StrCat(first, ", ", second);
}

std::string_view QualityKey(const StatisticsReadings& readings) {
  if (readings.chosen) {
    return "statistics.quality_chosen";
  }
  switch (readings.cap) {
    case StatisticsCap::kDisplay:
      return "statistics.quality_auto_size";
    case StatisticsCap::kDecode:
      return "statistics.quality_auto_device";
    case StatisticsCap::kSetting:
      return "statistics.quality_auto_setting";
    case StatisticsCap::kNone:
      break;
  }
  return "statistics.quality_auto";
}

std::string PictureValue(const StatisticsReadings& readings) {
  if (readings.width <= 0 || readings.height <= 0) {
    return std::string(kMissing);
  }
  std::string size = absl::StrCat(readings.width, " × ", readings.height);
  if (readings.fps.has_value()) {
    absl::StrAppend(&size, ", ", Trimmed(*readings.fps), " fps");
  }
  return size;
}

std::string CodecValue(const StatisticsReadings& readings) {
  if (readings.codec.empty() && readings.codec_string.empty()) {
    return std::string(kMissing);
  }
  const std::string name = JoinPresent(readings.codec, readings.range);
  return readings.codec_string.empty()
             ? name
             : absl::StrCat(name, " (", readings.codec_string, ")");
}

}

std::string StatisticsDecimal(double value) {
  const std::int64_t tenths = std::llround(value * 10);
  const std::int64_t size = std::abs(tenths);
  return absl::StrCat(tenths < 0 ? "-" : "", size / 10, ".", size % 10);
}

StatisticsGroups StatisticsRows(const StatisticsReadings& readings,
                                const StringCatalogue& catalogue,
                                std::optional<int> last_code, bool all) {
  const auto text = [&catalogue](
                        std::string_view key,
                        const std::vector<umbra::ui::TextArg>& args = {}) {
    return catalogue.Resolve(key, args);
  };
  const auto row = [&text](std::string_view key, std::string value) {
    return StatisticsRow{
        .id = std::string(key), .label = text(key), .value = std::move(value)};
  };
  const StatisticsPoint* last =
      StatisticsPointAt(readings.points, std::nullopt);
  StatisticsGroups groups;
  auto& [picture, playback, session] = groups;

  picture.push_back(row("statistics.video", PictureValue(readings)));
  picture.push_back(row("statistics.quality", text(QualityKey(readings))));
  picture.push_back(row("statistics.codec", CodecValue(readings)));
  if (all && readings.bitrate_kbps.has_value()) {
    picture.push_back(
        row("statistics.bitrate",
            text("statistics.value_average",
                 {umbra::ui::TextArg{
                     .name = "value",
                     .value = OneDecimal(*readings.bitrate_kbps / 1000)}})));
  }
  const std::string audio =
      JoinPresent(readings.audio_name, readings.audio_codec);
  picture.push_back(
      row("statistics.audio", audio.empty() ? std::string(kMissing) : audio));

  if (all) {
    std::optional<double> network;
    std::optional<double> buffer;
    if (last != nullptr) {
      buffer = last->buffer_s;
      if (last->bandwidth_bps.has_value()) {
        network = *last->bandwidth_bps / 1e6;
      }
    }
    playback.push_back(
        row("statistics.network", WithUnit(OneDecimal(network), "Mbit/s")));
    const std::string ahead = OneDecimal(buffer);
    playback.push_back(
        row("statistics.buffer",
            ahead == kMissing
                ? ahead
                : text("statistics.value_ahead",
                       {umbra::ui::TextArg{.name = "value", .value = ahead}})));
  }
  std::string stalls(kMissing);
  std::string switches(kMissing);
  std::string dropped(kMissing);
  if (readings.recorded) {
    stalls = absl::StrCat(readings.stalls);
    if (readings.stalls > 0) {
      absl::StrAppend(&stalls, ", ",
                      Trimmed(std::round(readings.stalled_s * 10) / 10), " s");
    }
    switches = absl::StrCat(readings.switches);
    dropped = absl::StrCat(readings.dropped);
    if (readings.presented.has_value() && *readings.presented > 0) {
      const Locale locale = catalogue.GetLocale();
      dropped =
          text("statistics.value_dropped",
               {umbra::ui::TextArg{.name = "dropped",
                                   .value = Grouped(readings.dropped, locale)},
                umbra::ui::TextArg{
                    .name = "frames",
                    .value = Grouped(readings.dropped + *readings.presented,
                                     locale)}});
    }
  }
  playback.push_back(row("statistics.stalls", stalls));
  playback.push_back(row("statistics.quality_changes", switches));
  playback.push_back(row("statistics.dropped", dropped));
  std::string decoder(kMissing);
  if (readings.hardware.has_value()) {
    decoder = text(*readings.hardware ? "statistics.hardware"
                                      : "statistics.software");
  }
  playback.push_back(row("statistics.decoder", std::move(decoder)));

  session.push_back(row("statistics.time_to_start",
                        WithUnit(OneDecimal(readings.startup_s), "s")));
  if (all && readings.live && last != nullptr && last->latency_s.has_value()) {
    session.push_back(row("statistics.live_delay",
                          absl::StrCat(OneDecimal(last->latency_s), " s")));
  }
  if (last_code.has_value()) {
    session.push_back(
        row("statistics.last_code", absl::StrCat("LUX-", *last_code)));
  }
  if (!readings.session.empty()) {
    session.push_back(StatisticsRow{
        .id = "lux",
        .label = "Lux",
        .value = JoinPresent(readings.version, readings.session)});
  }
  return groups;
}

std::string StatisticsCopyText(const StatisticsReadings& readings,
                               const StringCatalogue& catalogue,
                               std::optional<int> last_code) {
  std::string text;
  for (const auto& group :
       StatisticsRows(readings, catalogue, last_code, true)) {
    for (const StatisticsRow& row : group) {
      absl::StrAppend(&text, text.empty() ? "" : "\n", row.label, ": ",
                      row.value);
    }
  }
  return text;
}

int StatisticsReadingAt(float fraction) {
  const double back = std::round(kStatisticsWindowSeconds *
                                 (1.0 - static_cast<double>(fraction)));
  return static_cast<int>(std::clamp(back, 0.0, kStatisticsWindowSeconds));
}

const StatisticsPoint* StatisticsPointAt(
    const std::vector<StatisticsPoint>& points,
    std::optional<int> seconds_back) {
  const double wanted = seconds_back.has_value() ? *seconds_back + 0.5 : -1.0e9;
  const StatisticsPoint* found = nullptr;
  for (const StatisticsPoint& point : points) {
    const bool closer =
        found == nullptr ||
        (seconds_back.has_value() ? std::fabs(point.age_s - wanted) <
                                        std::fabs(found->age_s - wanted)
                                  : point.age_s < found->age_s);
    if (closer) {
      found = &point;
    }
  }
  return found;
}

}
