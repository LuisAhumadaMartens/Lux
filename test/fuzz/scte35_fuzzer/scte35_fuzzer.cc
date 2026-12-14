#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/manifest/scte35.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  using umbra::manifest::Scte35TimedSignal;
  const std::span<const std::uint8_t> bytes(data, size);
  std::vector<Scte35TimedSignal> timed;
  const auto section = umbra::manifest::ParseScte35Section(bytes);
  if (section.ok()) {
    std::int64_t seconds = 0;
    for (const auto& signal : *section) {
      timed.push_back(Scte35TimedSignal{
          .signal = signal,
          .time = penumbra::MediaTime::FromMicroseconds(seconds * 1000000),
          .event_duration = penumbra::TimeDelta::Unknown()});
      seconds += 7;
    }
  }
  const std::string_view text(reinterpret_cast<const char*>(data), size);
  const auto decoded = umbra::manifest::ParseScte35Base64(text);
  if (decoded.ok()) {
    for (const auto& signal : *decoded) {
      timed.push_back(Scte35TimedSignal{
          .signal = signal,
          .time = penumbra::MediaTime::FromMicroseconds(3000000),
          .event_duration = penumbra::TimeDelta::FromSeconds(1)});
    }
  }
  static_cast<void>(umbra::manifest::AdBreaksFromScte35(timed));
  static_cast<void>(umbra::manifest::Scte35SignalsFromEmsg(
      umbra::manifest::kScte35BinaryScheme, bytes,
      penumbra::MediaTime::FromMicroseconds(0),
      penumbra::TimeDelta::Unknown()));
  return 0;
}
