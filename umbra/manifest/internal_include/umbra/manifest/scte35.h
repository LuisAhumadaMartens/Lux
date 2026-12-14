#ifndef UMBRA_MANIFEST_SCTE35_H_
#define UMBRA_MANIFEST_SCTE35_H_

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {

inline constexpr std::string_view kScte35BinaryScheme =
    "urn:scte:scte35:2013:bin";
inline constexpr std::string_view kScte35XmlScheme = "urn:scte:scte35:2013:xml";
inline constexpr std::string_view kScte35XmlBinaryScheme =
    "urn:scte:scte35:2014:xml+bin";

enum class Scte35SignalKind : std::uint8_t {
  kBreakStart,
  kBreakEnd,
  kCancel,
};

struct Scte35Signal {
  Scte35SignalKind kind = Scte35SignalKind::kBreakStart;
  std::uint32_t event_id = 0;
  penumbra::TimeDelta duration = penumbra::TimeDelta::Unknown();
  bool auto_return = false;

  friend bool operator==(const Scte35Signal&, const Scte35Signal&) = default;
};

struct Scte35TimedSignal {
  Scte35Signal signal;
  penumbra::MediaTime time = penumbra::MediaTime::Unknown();
  penumbra::TimeDelta event_duration = penumbra::TimeDelta::Unknown();

  friend bool operator==(const Scte35TimedSignal&,
                         const Scte35TimedSignal&) = default;
};

[[nodiscard]] penumbra::TimeDelta Scte35TicksToDelta(std::uint64_t ticks);

[[nodiscard]] Scte35Signal Scte35SpliceInsertSignal(
    std::uint32_t event_id, bool cancel, bool out_of_network,
    std::optional<std::uint64_t> duration_ticks, bool auto_return);

[[nodiscard]] std::optional<Scte35Signal> Scte35SegmentationSignal(
    std::uint32_t event_id, bool cancel, std::uint32_t type_id,
    std::optional<std::uint64_t> duration_ticks);

[[nodiscard]] absl::StatusOr<std::vector<Scte35Signal>> ParseScte35Section(
    std::span<const std::uint8_t> section);

[[nodiscard]] absl::StatusOr<std::vector<Scte35Signal>> ParseScte35Base64(
    std::string_view text);

[[nodiscard]] absl::StatusOr<std::vector<Scte35TimedSignal>>
Scte35SignalsFromEmsg(std::string_view scheme,
                      std::span<const std::uint8_t> message,
                      penumbra::MediaTime time,
                      penumbra::TimeDelta event_duration);

[[nodiscard]] std::string Scte35BreakId(std::uint32_t event_id);

[[nodiscard]] std::vector<AdBreak> AdBreaksFromScte35(
    std::span<const Scte35TimedSignal> signals);

}

#endif
