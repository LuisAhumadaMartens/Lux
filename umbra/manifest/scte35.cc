#include "umbra/manifest/scte35.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/media_time.h"
#include "umbra/codec/reader_util.h"
#include "umbra/manifest/manifest_error.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;

constexpr std::uint8_t kTableId = 0xFC;
constexpr std::size_t kSectionHeaderBytes = 3;
constexpr std::size_t kCrcBytes = 4;
constexpr std::size_t kFixedFieldBytes = 11;
constexpr std::uint8_t kCommandSpliceInsert = 0x05;
constexpr std::uint8_t kCommandTimeSignal = 0x06;
constexpr std::uint16_t kUnboundedCommandLength = 0xFFF;
constexpr std::uint8_t kSegmentationDescriptorTag = 0x02;
constexpr std::uint32_t kCueIdentifier = 0x43554549;
constexpr std::uint64_t kTicksPerSecond = 90000;
constexpr std::uint64_t kMicrosPerSecond = 1000000;
constexpr std::size_t kMaxSignals = 64;

constexpr std::array<std::uint32_t, 8> kStartTypes = {0x22, 0x30, 0x32, 0x34,
                                                      0x36, 0x38, 0x3A, 0x44};
constexpr std::array<std::uint32_t, 8> kEndTypes = {0x23, 0x31, 0x33, 0x35,
                                                    0x37, 0x39, 0x3B, 0x45};

std::uint32_t Crc32Mpeg2(std::span<const std::uint8_t> data) {
  std::uint32_t crc = 0xFFFFFFFF;
  for (const std::uint8_t byte : data) {
    crc ^= static_cast<std::uint32_t>(byte) << 24;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80000000) != 0 ? (crc << 1) ^ 0x04C11DB7 : crc << 1;
    }
  }
  return crc;
}

bool Contains(const std::array<std::uint32_t, 8>& types,
              std::uint32_t type_id) {
  return std::ranges::find(types, type_id) != types.end();
}

Scte35Signal CancelSignal(std::uint32_t event_id) {
  Scte35Signal signal;
  signal.kind = Scte35SignalKind::kCancel;
  signal.event_id = event_id;
  return signal;
}

void SkipSpliceTime(codec::BitstreamReader& reader) {
  if (reader.Flag()) {
    reader.Skip(6 + 33);
  } else {
    reader.Skip(7);
  }
}

absl::Status ParseSpliceInsert(std::span<const std::uint8_t> command,
                               std::vector<Scte35Signal>& signals) {
  codec::BitstreamReader reader(command, "SCTE-35 splice_insert");
  const std::uint32_t event_id = reader.Bits(32);
  const bool cancel = reader.Flag();
  reader.Skip(7);
  if (!reader.Ok()) {
    return reader.FirstError();
  }
  if (cancel) {
    signals.push_back(CancelSignal(event_id));
    return absl::OkStatus();
  }
  const bool out_of_network = reader.Flag();
  const bool program_splice = reader.Flag();
  const bool has_duration = reader.Flag();
  const bool immediate = reader.Flag();
  reader.Skip(4);
  if (program_splice) {
    if (!immediate) {
      SkipSpliceTime(reader);
    }
  } else {
    const std::uint32_t components = reader.Bits(8);
    for (std::uint32_t i = 0; i < components && reader.Ok(); ++i) {
      reader.Skip(8);
      if (!immediate) {
        SkipSpliceTime(reader);
      }
    }
  }
  std::optional<std::uint64_t> duration;
  bool auto_return = false;
  if (has_duration) {
    auto_return = reader.Flag();
    reader.Skip(6);
    duration = reader.Bits64(33);
  }
  if (!reader.Ok()) {
    return reader.FirstError();
  }
  signals.push_back(Scte35SpliceInsertSignal(event_id, false, out_of_network,
                                             duration, auto_return));
  return absl::OkStatus();
}

absl::Status ParseSegmentation(std::span<const std::uint8_t> body,
                               std::vector<Scte35Signal>& signals) {
  codec::BitstreamReader reader(body, "SCTE-35 segmentation_descriptor");
  const std::uint32_t event_id = reader.Bits(32);
  const bool cancel = reader.Flag();
  reader.Skip(7);
  if (!reader.Ok()) {
    return reader.FirstError();
  }
  if (cancel) {
    signals.push_back(CancelSignal(event_id));
    return absl::OkStatus();
  }
  const bool program = reader.Flag();
  const bool has_duration = reader.Flag();
  const bool unrestricted = reader.Flag();
  reader.Skip(5);
  static_cast<void>(unrestricted);
  if (!program) {
    const std::uint32_t components = reader.Bits(8);
    for (std::uint32_t i = 0; i < components && reader.Ok(); ++i) {
      reader.Skip(8 + 7 + 33);
    }
  }
  std::optional<std::uint64_t> duration;
  if (has_duration) {
    duration = reader.Bits64(40);
  }
  reader.Skip(8);
  const std::uint32_t upid_length = reader.Bits(8);
  reader.Skip(static_cast<std::size_t>(upid_length) * 8);
  const std::uint32_t type_id = reader.Bits(8);
  if (!reader.Ok()) {
    return reader.FirstError();
  }
  const auto signal =
      Scte35SegmentationSignal(event_id, false, type_id, duration);
  if (signal.has_value()) {
    signals.push_back(*signal);
  }
  return absl::OkStatus();
}

absl::Status ParseDescriptors(std::span<const std::uint8_t> loop,
                              std::vector<Scte35Signal>& signals) {
  codec::RecordReader reader(loop, "SCTE-35 descriptor loop");
  while (reader.remaining() > 0) {
    const auto tag = reader.U8();
    if (!tag.ok()) {
      return tag.status();
    }
    const auto length = reader.U8();
    if (!length.ok()) {
      return length.status();
    }
    const auto body = reader.Take(*length);
    if (!body.ok()) {
      return body.status();
    }
    if (*tag != kSegmentationDescriptorTag || body->size() < 4) {
      continue;
    }
    codec::RecordReader identifier(*body, "SCTE-35 descriptor identifier");
    const auto cue = identifier.U32();
    if (!cue.ok() || *cue != kCueIdentifier) {
      continue;
    }
    absl::Status status = ParseSegmentation(body->subspan(4), signals);
    if (!status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

}

TimeDelta Scte35TicksToDelta(std::uint64_t ticks) {
  const std::uint64_t micros = ticks * kMicrosPerSecond / kTicksPerSecond;
  return TimeDelta::FromMicroseconds(static_cast<std::int64_t>(micros));
}

Scte35Signal Scte35SpliceInsertSignal(
    std::uint32_t event_id, bool cancel, bool out_of_network,
    std::optional<std::uint64_t> duration_ticks, bool auto_return) {
  if (cancel) {
    return CancelSignal(event_id);
  }
  Scte35Signal signal;
  signal.event_id = event_id;
  signal.kind = out_of_network ? Scte35SignalKind::kBreakStart
                               : Scte35SignalKind::kBreakEnd;
  signal.auto_return = out_of_network && auto_return;
  if (out_of_network && duration_ticks.has_value()) {
    signal.duration = Scte35TicksToDelta(*duration_ticks);
  }
  return signal;
}

std::optional<Scte35Signal> Scte35SegmentationSignal(
    std::uint32_t event_id, bool cancel, std::uint32_t type_id,
    std::optional<std::uint64_t> duration_ticks) {
  if (cancel) {
    return CancelSignal(event_id);
  }
  Scte35Signal signal;
  signal.event_id = event_id;
  if (Contains(kStartTypes, type_id)) {
    signal.kind = Scte35SignalKind::kBreakStart;
    if (duration_ticks.has_value() && *duration_ticks > 0) {
      signal.duration = Scte35TicksToDelta(*duration_ticks);
    }
    return signal;
  }
  if (Contains(kEndTypes, type_id)) {
    signal.kind = Scte35SignalKind::kBreakEnd;
    return signal;
  }
  return std::nullopt;
}

absl::StatusOr<std::vector<Scte35Signal>> ParseScte35Section(
    std::span<const std::uint8_t> section) {
  if (section.size() < kSectionHeaderBytes + kFixedFieldBytes + kCrcBytes) {
    return InvalidManifest("SCTE-35 section is too short");
  }
  if (section[0] != kTableId) {
    return InvalidManifest("SCTE-35 table_id is not 0xFC");
  }
  const std::size_t section_length =
      (static_cast<std::size_t>(section[1] & 0x0F) << 8) | section[2];
  const std::size_t total = kSectionHeaderBytes + section_length;
  if (total > section.size() || section_length < kFixedFieldBytes + kCrcBytes) {
    return InvalidManifest("SCTE-35 section_length is invalid");
  }
  const std::span<const std::uint8_t> whole = section.first(total);
  if (Crc32Mpeg2(whole) != 0) {
    return InvalidManifest("SCTE-35 CRC_32 does not match");
  }
  const std::span<const std::uint8_t> body =
      whole.subspan(kSectionHeaderBytes, section_length - kCrcBytes);

  codec::BitstreamReader header(body.first(kFixedFieldBytes), "SCTE-35 header");
  const std::uint32_t protocol_version = header.Bits(8);
  const bool encrypted = header.Flag();
  header.Skip(6 + 33 + 8 + 12);
  const std::uint32_t command_length = header.Bits(12);
  const std::uint32_t command_type = header.Bits(8);
  if (!header.Ok()) {
    return header.FirstError();
  }
  if (protocol_version != 0) {
    return InvalidManifest("SCTE-35 protocol_version is not supported");
  }
  if (encrypted) {
    return absl::UnimplementedError(
        "encrypted SCTE-35 sections are not supported");
  }
  if (command_length == kUnboundedCommandLength) {
    return InvalidManifest("SCTE-35 splice_command_length is unbounded");
  }
  codec::RecordReader rest(body.subspan(kFixedFieldBytes), "SCTE-35 section");
  const auto command = rest.Take(command_length);
  if (!command.ok()) {
    return command.status();
  }
  const auto loop_length = rest.U16();
  if (!loop_length.ok()) {
    return loop_length.status();
  }
  const auto loop = rest.Take(*loop_length);
  if (!loop.ok()) {
    return loop.status();
  }

  std::vector<Scte35Signal> signals;
  if (command_type == kCommandSpliceInsert) {
    absl::Status status = ParseSpliceInsert(*command, signals);
    if (!status.ok()) {
      return status;
    }
  } else if (command_type == kCommandTimeSignal) {
    absl::Status status = ParseDescriptors(*loop, signals);
    if (!status.ok()) {
      return status;
    }
  }
  return signals;
}

absl::StatusOr<std::vector<Scte35Signal>> ParseScte35Base64(
    std::string_view text) {
  std::string compact;
  compact.reserve(text.size());
  for (const char c : text) {
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
      compact.push_back(c);
    }
  }
  std::string decoded;
  if (!absl::Base64Unescape(compact, &decoded)) {
    return InvalidManifest("SCTE-35 payload is not valid base64");
  }
  return ParseScte35Section(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t*>(decoded.data()), decoded.size()));
}

absl::StatusOr<std::vector<Scte35TimedSignal>> Scte35SignalsFromEmsg(
    std::string_view scheme, std::span<const std::uint8_t> message,
    MediaTime time, TimeDelta event_duration) {
  if (scheme != kScte35BinaryScheme) {
    return std::vector<Scte35TimedSignal>();
  }
  auto signals = ParseScte35Section(message);
  if (!signals.ok()) {
    return signals.status();
  }
  std::vector<Scte35TimedSignal> timed;
  timed.reserve(signals->size());
  for (const Scte35Signal& signal : *signals) {
    timed.push_back(Scte35TimedSignal{
        .signal = signal, .time = time, .event_duration = event_duration});
  }
  return timed;
}

std::string Scte35BreakId(std::uint32_t event_id) {
  return absl::StrCat("scte35-", event_id);
}

namespace {

class BreakBuilder {
 public:
  void Apply(const Scte35TimedSignal& timed) {
    switch (timed.signal.kind) {
      case Scte35SignalKind::kBreakStart:
        Start(timed);
        break;
      case Scte35SignalKind::kBreakEnd:
        End(timed);
        break;
      case Scte35SignalKind::kCancel:
        Cancel(timed.signal.event_id);
        break;
    }
  }

  std::vector<AdBreak> Take() { return std::move(breaks_); }

 private:
  [[nodiscard]] std::optional<std::size_t> Find(const std::string& id) const {
    for (std::size_t i = 0; i < breaks_.size(); ++i) {
      if (breaks_[i].id == id) {
        return i;
      }
    }
    return std::nullopt;
  }

  void Start(const Scte35TimedSignal& timed) {
    const std::string id = Scte35BreakId(timed.signal.event_id);
    if (Find(id).has_value() || breaks_.size() >= kMaxSignals) {
      return;
    }
    AdBreak ad_break;
    ad_break.id = id;
    ad_break.start = timed.time;
    ad_break.duration = timed.event_duration.is_finite()
                            ? timed.event_duration
                            : timed.signal.duration;
    if (!ad_break.duration.is_finite()) {
      open_.push_back(breaks_.size());
    }
    breaks_.push_back(std::move(ad_break));
  }

  void End(const Scte35TimedSignal& timed) {
    const std::string id = Scte35BreakId(timed.signal.event_id);
    std::optional<std::size_t> target;
    for (const std::size_t index : std::views::reverse(open_)) {
      if (breaks_[index].start > timed.time) {
        continue;
      }
      if (breaks_[index].id == id) {
        target = index;
        break;
      }
      if (!target.has_value()) {
        target = index;
      }
    }
    if (!target.has_value()) {
      return;
    }
    breaks_[*target].duration = timed.time - breaks_[*target].start;
    std::erase(open_, *target);
  }

  void Cancel(std::uint32_t event_id) {
    const auto found = Find(Scte35BreakId(event_id));
    if (!found.has_value()) {
      return;
    }
    const std::size_t index = *found;
    breaks_.erase(breaks_.begin() + static_cast<std::ptrdiff_t>(index));
    std::erase(open_, index);
    for (std::size_t& position : open_) {
      if (position > index) {
        --position;
      }
    }
  }

  std::vector<AdBreak> breaks_;
  std::vector<std::size_t> open_;
};

}

std::vector<AdBreak> AdBreaksFromScte35(
    std::span<const Scte35TimedSignal> signals) {
  std::vector<Scte35TimedSignal> ordered(signals.begin(), signals.end());
  std::ranges::stable_sort(ordered, {}, &Scte35TimedSignal::time);
  BreakBuilder builder;
  for (const Scte35TimedSignal& timed : ordered) {
    if (timed.time.is_finite()) {
      builder.Apply(timed);
    }
  }
  return builder.Take();
}

}
