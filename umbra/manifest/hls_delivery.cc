#include "umbra/manifest/hls_delivery.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/time/time.h"
#include "umbra/base/time_ticks.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/manifest_error.h"

namespace umbra::manifest {
namespace {

constexpr std::string_view kMediaSequenceTag = "#EXT-X-MEDIA-SEQUENCE:";
constexpr std::string_view kTargetDurationTag = "#EXT-X-TARGETDURATION:";
constexpr std::string_view kPartInfTag = "#EXT-X-PART-INF:";
constexpr std::string_view kServerControlTag = "#EXT-X-SERVER-CONTROL:";
constexpr std::string_view kPartTag = "#EXT-X-PART:";
constexpr std::string_view kSkipTag = "#EXT-X-SKIP:";
constexpr std::string_view kDateRangeTag = "#EXT-X-DATERANGE:";
constexpr std::string_view kKeyTag = "#EXT-X-KEY:";
constexpr std::string_view kMapTag = "#EXT-X-MAP:";
constexpr std::string_view kByteRangeTag = "#EXT-X-BYTERANGE:";
constexpr std::string_view kEndListTag = "#EXT-X-ENDLIST";
constexpr absl::Duration kBackoffBase = absl::Milliseconds(500);
constexpr absl::Duration kBackoffCap = absl::Seconds(4);
constexpr std::int64_t kBackoffMaxShift = 3;

std::vector<std::string_view> SplitLines(std::string_view text) {
  std::vector<std::string_view> lines;
  std::size_t start = 0;
  while (start <= text.size()) {
    std::size_t end = text.find('\n', start);
    const bool last = end == std::string_view::npos;
    if (last) {
      end = text.size();
    }
    std::string_view line = text.substr(start, end - start);
    while (!line.empty() &&
           (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
      line.remove_suffix(1);
    }
    if (!last || !line.empty()) {
      lines.push_back(line);
    }
    if (last) {
      break;
    }
    start = end + 1;
  }
  return lines;
}

bool IsUriLine(std::string_view line) {
  return !line.empty() && line.front() != '#';
}

bool StartsWith(std::string_view line, std::string_view prefix) {
  return line.starts_with(prefix);
}

bool IsHeaderLine(std::string_view line) {
  static constexpr std::array<std::string_view, 15> kHeaderTags = {
      "#EXTM3U",
      "#EXT-X-VERSION:",
      "#EXT-X-TARGETDURATION:",
      "#EXT-X-MEDIA-SEQUENCE:",
      "#EXT-X-DISCONTINUITY-SEQUENCE:",
      "#EXT-X-PLAYLIST-TYPE:",
      "#EXT-X-PART-INF:",
      "#EXT-X-SERVER-CONTROL:",
      "#EXT-X-INDEPENDENT-SEGMENTS",
      "#EXT-X-START:",
      "#EXT-X-DEFINE:",
      "#EXT-X-I-FRAMES-ONLY",
      "#EXT-X-ALLOW-CACHE:",
      "#EXT-X-ENDLIST",
      "#EXT-X-SKIP:"};
  if (line.empty()) {
    return true;
  }
  if (!StartsWith(line, "#EXT")) {
    return line.front() == '#';
  }
  return std::ranges::any_of(kHeaderTags, [line](std::string_view tag) {
    return StartsWith(line, tag);
  });
}

absl::StatusOr<std::int64_t> ParseInteger(std::string_view value,
                                          std::string_view tag) {
  std::int64_t parsed = 0;
  if (!absl::SimpleAtoi(value, &parsed) || parsed < 0) {
    return InvalidManifest(absl::StrCat("invalid ", tag, " value"));
  }
  return parsed;
}

absl::StatusOr<absl::Duration> ParseSeconds(std::string_view value,
                                            std::string_view tag) {
  double seconds = 0;
  if (!absl::SimpleAtod(value, &seconds) || !std::isfinite(seconds) ||
      seconds < 0 || seconds > 86400.0) {
    return InvalidManifest(absl::StrCat("invalid ", tag, " value"));
  }
  return absl::Seconds(seconds);
}

const HlsAttribute* Find(const std::vector<HlsAttribute>& attributes,
                         std::string_view name) {
  for (const HlsAttribute& attribute : attributes) {
    if (attribute.name == name) {
      return &attribute;
    }
  }
  return nullptr;
}

bool IsYes(const std::vector<HlsAttribute>& attributes, std::string_view name) {
  const HlsAttribute* attribute = Find(attributes, name);
  return attribute != nullptr && !attribute->quoted &&
         attribute->value == "YES";
}

bool IsDeliveryDirective(std::string_view parameter) {
  const std::string_view name = parameter.substr(0, parameter.find('='));
  return name == "_HLS_msn" || name == "_HLS_part" || name == "_HLS_skip";
}

struct DateRangeLine {
  std::string id;
  std::string_view line;
};

std::optional<std::string> DateRangeId(std::string_view line) {
  auto attributes = ParseHlsAttributeList(line.substr(kDateRangeTag.size()));
  if (!attributes.ok()) {
    return std::nullopt;
  }
  const HlsAttribute* id = Find(*attributes, "ID");
  if (id == nullptr) {
    return std::nullopt;
  }
  return id->value;
}

struct DecomposedPlaylist {
  std::vector<std::vector<std::string_view>> blocks;
  std::vector<DateRangeLine> date_ranges;
};

DecomposedPlaylist Decompose(const std::vector<std::string_view>& lines) {
  DecomposedPlaylist result;
  std::vector<std::string_view> current;
  bool in_blocks = false;
  for (const std::string_view line : lines) {
    if (StartsWith(line, kDateRangeTag)) {
      if (auto id = DateRangeId(line); id.has_value()) {
        result.date_ranges.push_back({.id = *std::move(id), .line = line});
      }
      continue;
    }
    if (!in_blocks) {
      if (IsHeaderLine(line)) {
        continue;
      }
      in_blocks = true;
    }
    current.push_back(line);
    if (IsUriLine(line)) {
      result.blocks.push_back(std::move(current));
      current.clear();
    }
  }
  return result;
}

std::string KeyFormat(const std::vector<HlsAttribute>& attributes) {
  const HlsAttribute* format = Find(attributes, "KEYFORMAT");
  return format == nullptr ? std::string("identity") : format->value;
}

struct CarriedState {
  std::optional<std::string> map;
  std::map<std::string, std::string> map_keys;
  std::map<std::string, std::string> keys;
  std::optional<std::int64_t> range_cursor;
};

void AdvanceRangeCursor(std::string_view line,
                        std::optional<std::int64_t>& cursor) {
  const std::string_view value = line.substr(kByteRangeTag.size());
  const std::size_t at = value.find('@');
  std::int64_t length = 0;
  std::int64_t offset = 0;
  if (!absl::SimpleAtoi(value.substr(0, at), &length) || length <= 0) {
    cursor.reset();
    return;
  }
  if (at == std::string_view::npos) {
    if (cursor.has_value() &&
        *cursor <= std::numeric_limits<std::int64_t>::max() - length) {
      cursor = *cursor + length;
    } else {
      cursor.reset();
    }
    return;
  }
  if (!absl::SimpleAtoi(value.substr(at + 1), &offset) || offset < 0) {
    cursor.reset();
    return;
  }
  if (offset > std::numeric_limits<std::int64_t>::max() - length) {
    cursor.reset();
    return;
  }
  cursor = offset + length;
}

std::optional<CarriedState> CollectState(
    const std::vector<std::vector<std::string_view>>& blocks,
    std::size_t count) {
  CarriedState state;
  for (std::size_t index = 0; index < count; ++index) {
    for (const std::string_view line : blocks[index]) {
      if (StartsWith(line, kMapTag)) {
        state.map = std::string(line);
        state.map_keys = state.keys;
      } else if (StartsWith(line, kByteRangeTag)) {
        AdvanceRangeCursor(line, state.range_cursor);
      } else if (StartsWith(line, kKeyTag)) {
        auto attributes = ParseHlsAttributeList(line.substr(kKeyTag.size()));
        if (!attributes.ok()) {
          return std::nullopt;
        }
        const HlsAttribute* method = Find(*attributes, "METHOD");
        const std::string format = KeyFormat(*attributes);
        if (method != nullptr && method->value == "NONE") {
          state.keys.erase(format);
        } else {
          state.keys[format] = std::string(line);
        }
      }
    }
  }
  return state;
}

struct BlockDeclarations {
  bool map = false;
  std::set<std::string> key_formats;
  std::map<std::string, std::string_view> first_keys;
};

std::optional<BlockDeclarations> Declarations(
    const std::vector<std::string_view>& block) {
  BlockDeclarations declarations;
  for (const std::string_view line : block) {
    if (StartsWith(line, kMapTag)) {
      declarations.map = true;
    } else if (StartsWith(line, kKeyTag)) {
      auto attributes = ParseHlsAttributeList(line.substr(kKeyTag.size()));
      if (!attributes.ok()) {
        return std::nullopt;
      }
      const std::string format = KeyFormat(*attributes);
      declarations.key_formats.insert(format);
      declarations.first_keys.try_emplace(format, line);
    }
  }
  return declarations;
}

std::string Join(const std::vector<std::string_view>& lines) {
  std::string out;
  for (const std::string_view line : lines) {
    out.append(line);
    out.push_back('\n');
  }
  return out;
}

absl::StatusOr<std::vector<HlsAttribute>> TagAttributes(std::string_view line,
                                                        std::string_view tag) {
  return ParseHlsAttributeList(line.substr(tag.size()));
}

absl::Status ApplyPartInf(std::string_view line, HlsPlaylistSummary& summary) {
  auto attributes = TagAttributes(line, kPartInfTag);
  if (!attributes.ok()) {
    return attributes.status();
  }
  if (const HlsAttribute* target = Find(*attributes, "PART-TARGET");
      target != nullptr) {
    auto value = ParseSeconds(target->value, "part target");
    if (!value.ok()) {
      return value.status();
    }
    summary.part_target = *value;
  }
  return absl::OkStatus();
}

absl::Status ApplyServerControl(std::string_view line,
                                HlsPlaylistSummary& summary) {
  auto attributes = TagAttributes(line, kServerControlTag);
  if (!attributes.ok()) {
    return attributes.status();
  }
  summary.can_block_reload = IsYes(*attributes, "CAN-BLOCK-RELOAD");
  summary.can_skip_date_ranges = IsYes(*attributes, "CAN-SKIP-DATERANGES");
  if (const HlsAttribute* skip = Find(*attributes, "CAN-SKIP-UNTIL");
      skip != nullptr) {
    auto value = ParseSeconds(skip->value, "skip boundary");
    if (!value.ok()) {
      return value.status();
    }
    summary.can_skip_until = *value;
  }
  return absl::OkStatus();
}

absl::Status ApplySkip(std::string_view line, HlsPlaylistSummary& summary) {
  auto attributes = TagAttributes(line, kSkipTag);
  if (!attributes.ok()) {
    return attributes.status();
  }
  const HlsAttribute* skipped = Find(*attributes, "SKIPPED-SEGMENTS");
  if (skipped == nullptr) {
    return InvalidManifest("EXT-X-SKIP without SKIPPED-SEGMENTS");
  }
  auto value = ParseInteger(skipped->value, "skipped segments");
  if (!value.ok()) {
    return value.status();
  }
  summary.skipped_segments = *value;
  summary.has_skip = true;
  return absl::OkStatus();
}

absl::Status ApplyTag(std::string_view line, HlsPlaylistSummary& summary) {
  if (StartsWith(line, kMediaSequenceTag)) {
    auto value =
        ParseInteger(line.substr(kMediaSequenceTag.size()), "media sequence");
    if (value.ok()) {
      summary.media_sequence = *value;
    }
    return value.status();
  }
  if (StartsWith(line, kTargetDurationTag)) {
    auto value = ParseSeconds(line.substr(kTargetDurationTag.size()), "target");
    if (value.ok()) {
      summary.target_duration = *value;
    }
    return value.status();
  }
  if (StartsWith(line, kPartInfTag)) {
    return ApplyPartInf(line, summary);
  }
  if (StartsWith(line, kServerControlTag)) {
    return ApplyServerControl(line, summary);
  }
  if (StartsWith(line, kPartTag)) {
    ++summary.trailing_parts;
  } else if (StartsWith(line, kSkipTag)) {
    return ApplySkip(line, summary);
  } else if (line == kEndListTag) {
    summary.ended = true;
  }
  return absl::OkStatus();
}

struct SkipTag {
  std::size_t index = 0;
  bool recently_removed_present = false;
  std::set<std::string> recently_removed;
};

absl::StatusOr<SkipTag> FindSkipTag(
    const std::vector<std::string_view>& delta_lines) {
  SkipTag tag;
  bool found = false;
  for (std::size_t index = 0; index < delta_lines.size(); ++index) {
    if (!StartsWith(delta_lines[index], kSkipTag)) {
      continue;
    }
    if (found) {
      return InvalidManifest("more than one EXT-X-SKIP tag");
    }
    found = true;
    tag.index = index;
  }
  if (!found) {
    return InvalidManifest("delta playlist has no EXT-X-SKIP tag");
  }
  auto attributes = TagAttributes(delta_lines[tag.index], kSkipTag);
  if (!attributes.ok()) {
    return attributes.status();
  }
  if (const HlsAttribute* removed =
          Find(*attributes, "RECENTLY-REMOVED-DATERANGES");
      removed != nullptr) {
    tag.recently_removed_present = true;
    for (const std::string_view id :
         absl::StrSplit(removed->value, '\t', absl::SkipEmpty())) {
      tag.recently_removed.emplace(id);
    }
  }
  return tag;
}

void AppendHeldDateRanges(const std::vector<std::string_view>& delta_lines,
                          const SkipTag& skip,
                          const std::vector<DateRangeLine>& held_ranges,
                          std::vector<std::string_view>& merged) {
  std::set<std::string> present;
  for (const std::string_view line : delta_lines) {
    if (!StartsWith(line, kDateRangeTag)) {
      continue;
    }
    if (auto id = DateRangeId(line); id.has_value()) {
      present.insert(*std::move(id));
    }
  }
  for (const DateRangeLine& range : held_ranges) {
    if (!present.contains(range.id) &&
        !skip.recently_removed.contains(range.id)) {
      merged.push_back(range.line);
    }
  }
}

struct Splice {
  std::vector<std::string> keys;
  std::vector<std::string> map_keys;
  std::vector<std::string> keys_after_map;
  std::set<std::string_view> repeated_map_keys;
  std::string map;
  std::string byte_range;
  bool carry_map = false;
};

std::string ClearKeyLine(std::string_view format) {
  if (format == "identity") {
    return "#EXT-X-KEY:METHOD=NONE";
  }
  return absl::StrCat("#EXT-X-KEY:METHOD=NONE,KEYFORMAT=\"", format, "\"");
}

std::optional<std::string> ResolveFirstByteRange(
    const std::vector<std::string_view>& block,
    std::optional<std::int64_t> cursor) {
  for (const std::string_view line : block) {
    if (!StartsWith(line, kByteRangeTag) ||
        line.find('@') != std::string_view::npos) {
      continue;
    }
    if (!cursor.has_value()) {
      return std::nullopt;
    }
    return absl::StrCat(line, "@", *cursor);
  }
  return std::string();
}

void PlanCarriedMap(const CarriedState& state, std::string map,
                    const BlockDeclarations& declared, Splice& splice) {
  splice.carry_map = true;
  splice.map = std::move(map);
  for (const auto& entry : state.map_keys) {
    splice.map_keys.push_back(entry.second);
    const auto declared_key = declared.first_keys.find(entry.first);
    if (declared_key != declared.first_keys.end() &&
        declared_key->second == entry.second) {
      splice.repeated_map_keys.insert(declared_key->second);
    }
  }
  for (const auto& [format, line] : state.keys) {
    if (declared.key_formats.contains(format)) {
      continue;
    }
    const auto at_map = state.map_keys.find(format);
    if (at_map == state.map_keys.end() || at_map->second != line) {
      splice.keys_after_map.push_back(line);
    }
  }
  for (const auto& entry : state.map_keys) {
    if (!state.keys.contains(entry.first) &&
        !declared.key_formats.contains(entry.first)) {
      splice.keys_after_map.push_back(ClearKeyLine(entry.first));
    }
  }
}

std::optional<Splice> PlanSplice(const DecomposedPlaylist& held,
                                 std::size_t first) {
  const auto state = CollectState(held.blocks, first);
  const auto declared = Declarations(held.blocks[first]);
  if (!state.has_value() || !declared.has_value()) {
    return std::nullopt;
  }
  Splice splice;
  auto byte_range =
      ResolveFirstByteRange(held.blocks[first], state->range_cursor);
  if (!byte_range.has_value()) {
    return std::nullopt;
  }
  splice.byte_range = *std::move(byte_range);
  for (const auto& [format, line] : state->keys) {
    if (!declared->key_formats.contains(format)) {
      splice.keys.push_back(line);
    }
  }
  if (state->map.has_value() && !declared->map) {
    PlanCarriedMap(*state, *state->map, *declared, splice);
  }
  return splice;
}

void AppendCarriedMap(const Splice& splice,
                      std::vector<std::string_view>& merged) {
  for (const std::string& key : splice.map_keys) {
    merged.emplace_back(key);
  }
  merged.emplace_back(splice.map);
  for (const std::string& key : splice.keys_after_map) {
    merged.emplace_back(key);
  }
}

void AppendFirstBlock(const std::vector<std::string_view>& block,
                      const Splice& splice, bool& map_pending,
                      std::vector<std::string_view>& merged) {
  std::set<std::string_view> repeated = splice.repeated_map_keys;
  for (const std::string_view line : block) {
    if (repeated.erase(line) > 0) {
      continue;
    }
    if (map_pending && line != "#EXT-X-DISCONTINUITY") {
      AppendCarriedMap(splice, merged);
      map_pending = false;
    }
    if (!splice.byte_range.empty() && StartsWith(line, kByteRangeTag)) {
      merged.emplace_back(splice.byte_range);
    } else {
      merged.push_back(line);
    }
  }
}

void AppendSplice(const DecomposedPlaylist& held, std::size_t first,
                  std::size_t count, const Splice& splice,
                  std::vector<std::string_view>& merged) {
  if (!splice.carry_map) {
    for (const std::string& line : splice.keys) {
      merged.emplace_back(line);
    }
  }
  bool map_pending = splice.carry_map;
  if (count > 0) {
    AppendFirstBlock(held.blocks[first], splice, map_pending, merged);
  }
  for (std::size_t index = first + 1; index < first + count; ++index) {
    for (const std::string_view line : held.blocks[index]) {
      if (map_pending && line != "#EXT-X-DISCONTINUITY") {
        AppendCarriedMap(splice, merged);
        map_pending = false;
      }
      merged.push_back(line);
    }
  }
}

}

std::int64_t HlsPlaylistSummary::NextSequence() const {
  constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
  std::int64_t next = media_sequence;
  for (const std::int64_t count : {skipped_segments, segment_count}) {
    next = count > kMax - next ? kMax : next + count;
  }
  return next;
}

absl::StatusOr<HlsPlaylistSummary> SummarizeHlsPlaylist(std::string_view text) {
  HlsPlaylistSummary summary;
  for (const std::string_view line : SplitLines(text)) {
    if (IsUriLine(line)) {
      ++summary.segment_count;
      summary.trailing_parts = 0;
      continue;
    }
    if (absl::Status status = ApplyTag(line, summary); !status.ok()) {
      return status;
    }
  }
  return summary;
}

std::string StripHlsDeliveryDirectives(std::string_view uri) {
  std::string_view fragment;
  if (const std::size_t hash = uri.find('#'); hash != std::string_view::npos) {
    fragment = uri.substr(hash);
    uri = uri.substr(0, hash);
  }
  const std::size_t question = uri.find('?');
  if (question == std::string_view::npos) {
    return absl::StrCat(uri, fragment);
  }
  std::vector<std::string_view> kept;
  for (const std::string_view parameter :
       absl::StrSplit(uri.substr(question + 1), '&', absl::SkipEmpty())) {
    if (!IsDeliveryDirective(parameter)) {
      kept.push_back(parameter);
    }
  }
  if (kept.empty()) {
    return absl::StrCat(uri.substr(0, question), fragment);
  }
  return absl::StrCat(uri.substr(0, question), "?", absl::StrJoin(kept, "&"),
                      fragment);
}

std::string AddHlsDeliveryDirectives(std::string_view uri,
                                     const HlsDeliveryDirectives& directives) {
  std::vector<std::string> added;
  if (directives.msn.has_value()) {
    added.push_back(absl::StrCat("_HLS_msn=", *directives.msn));
  }
  if (directives.part.has_value()) {
    added.push_back(absl::StrCat("_HLS_part=", *directives.part));
  }
  if (directives.skip == HlsDeliveryDirectives::Skip::kYes) {
    added.emplace_back("_HLS_skip=YES");
  } else if (directives.skip == HlsDeliveryDirectives::Skip::kV2) {
    added.emplace_back("_HLS_skip=v2");
  }
  std::string base = StripHlsDeliveryDirectives(uri);
  if (added.empty()) {
    return base;
  }
  std::string fragment;
  if (const std::size_t hash = base.find('#'); hash != std::string::npos) {
    fragment = base.substr(hash);
    base.resize(hash);
  }
  base.append(base.find('?') == std::string::npos ? "?" : "&");
  base.append(absl::StrJoin(added, "&"));
  base.append(fragment);
  return base;
}

absl::StatusOr<HlsDeltaMerge> MergeHlsDeltaPlaylist(std::string_view held,
                                                    std::string_view delta) {
  auto delta_summary = SummarizeHlsPlaylist(delta);
  if (!delta_summary.ok()) {
    return delta_summary.status();
  }
  if (!delta_summary->has_skip) {
    return InvalidManifest("delta playlist has no EXT-X-SKIP tag");
  }
  const std::vector<std::string_view> delta_lines = SplitLines(delta);
  auto skip = FindSkipTag(delta_lines);
  if (!skip.ok()) {
    return skip.status();
  }

  HlsDeltaMerge result;
  auto held_summary = SummarizeHlsPlaylist(held);
  if (!held_summary.ok() || held_summary->has_skip) {
    return result;
  }
  const std::int64_t skipped = delta_summary->skipped_segments;
  const std::int64_t offset =
      delta_summary->media_sequence - held_summary->media_sequence;
  const std::vector<std::string_view> held_lines = SplitLines(held);
  const DecomposedPlaylist held_parts = Decompose(held_lines);
  const auto held_blocks = static_cast<std::int64_t>(held_parts.blocks.size());
  if (offset < 0 || offset > held_blocks || skipped > held_blocks - offset) {
    return result;
  }

  std::vector<std::string_view> merged;
  merged.reserve(delta_lines.size());
  merged.insert(merged.end(), delta_lines.begin(),
                delta_lines.begin() + static_cast<std::ptrdiff_t>(skip->index));
  if (skip->recently_removed_present) {
    AppendHeldDateRanges(delta_lines, *skip, held_parts.date_ranges, merged);
  }
  std::optional<Splice> splice;
  if (skipped > 0) {
    const auto first = static_cast<std::size_t>(offset);
    splice = PlanSplice(held_parts, first);
    if (!splice.has_value()) {
      return result;
    }
    AppendSplice(held_parts, first, static_cast<std::size_t>(skipped), *splice,
                 merged);
  }
  merged.insert(
      merged.end(),
      delta_lines.begin() + static_cast<std::ptrdiff_t>(skip->index) + 1,
      delta_lines.end());
  result.outcome = HlsDeltaMergeOutcome::kMerged;
  result.text = Join(merged);
  return result;
}

HlsDeliveryState::HlsDeliveryState(HlsDeliveryOptions options)
    : options_(options) {}

bool HlsDeliveryState::BlockingAdvertised() const {
  return options_.blocking_reload && summary_.has_value() &&
         summary_->can_block_reload && !summary_->ended;
}

HlsReloadRequest HlsDeliveryState::NextRequest(std::string_view playlist_uri,
                                               base::TimeTicks now,
                                               bool allow_blocking) {
  HlsReloadRequest request;
  HlsDeliveryDirectives directives;
  last_request_delta_ = false;
  last_request_blocking_ = false;
  if (summary_.has_value() && !force_full_ && !summary_->ended) {
    if (allow_blocking && BlockingAdvertised()) {
      directives.msn = summary_->NextSequence();
      if (summary_->part_target.has_value()) {
        directives.part = summary_->trailing_parts;
      }
      request.blocking = true;
      last_request_blocking_ = true;
      if (summary_->target_duration.has_value() &&
          options_.blocking_reload_timeout_factor > 0) {
        request.timeout = *summary_->target_duration *
                          options_.blocking_reload_timeout_factor;
      }
    }
    if (options_.delta_updates && summary_->can_skip_until.has_value() &&
        *summary_->can_skip_until > absl::ZeroDuration() &&
        now - held_at_ <= *summary_->can_skip_until / 2) {
      directives.skip = summary_->can_skip_date_ranges
                            ? HlsDeliveryDirectives::Skip::kV2
                            : HlsDeliveryDirectives::Skip::kYes;
      request.delta = true;
      last_request_delta_ = true;
    }
  }
  if (!summary_.has_value() && seed_.has_value() && !force_full_) {
    if (allow_blocking && options_.blocking_reload) {
      directives.msn = seed_->msn;
      directives.part = seed_->part;
      request.blocking = true;
      last_request_blocking_ = true;
    }
    seed_.reset();
  }
  request.uri = AddHlsDeliveryDirectives(playlist_uri, directives);
  return request;
}

void HlsDeliveryState::SeedFromRenditionReport(
    std::int64_t last_msn, std::optional<std::int64_t> last_part) {
  if (summary_.has_value() || last_msn < 0 ||
      (last_part.has_value() && *last_part < 0)) {
    return;
  }
  seed_ = Seed{.msn = last_msn, .part = last_part};
}

absl::StatusOr<HlsDeliveredPlaylist> HlsDeliveryState::OnPlaylist(
    std::string text, base::TimeTicks received_at) {
  auto summary = SummarizeHlsPlaylist(text);
  if (!summary.ok()) {
    return summary.status();
  }
  HlsDeliveredPlaylist delivered;
  if (summary->has_skip) {
    if (!last_request_delta_ || held_.empty()) {
      return InvalidManifest(
          "EXT-X-SKIP in reply to a request for a full playlist");
    }
    auto merged = MergeHlsDeltaPlaylist(held_, text);
    if (!merged.ok()) {
      return merged.status();
    }
    if (merged->outcome == HlsDeltaMergeOutcome::kNeedsFullReload) {
      force_full_ = true;
      last_request_delta_ = false;
      delivered.kind = HlsPlaylistKind::kReloadInFull;
      return delivered;
    }
    text = std::move(merged->text);
    summary = SummarizeHlsPlaylist(text);
    if (!summary.ok()) {
      return summary.status();
    }
    delivered.kind = HlsPlaylistKind::kDeltaMerged;
  } else {
    delivered.kind = HlsPlaylistKind::kFull;
  }
  delivered.progressed = text != held_;
  held_ = text;
  summary_ = *summary;
  held_at_ = received_at;
  force_full_ = false;
  last_request_delta_ = false;
  consecutive_unavailable_ = 0;
  delivered.text = std::move(text);
  return delivered;
}

HlsReloadFailure HlsDeliveryState::OnHttpFailure(int http_status) {
  HlsReloadFailure failure;
  const bool directed = last_request_blocking_ || last_request_delta_;
  last_request_delta_ = false;
  last_request_blocking_ = false;
  if (!directed) {
    return failure;
  }
  if (http_status == 400) {
    force_full_ = true;
    failure.action = HlsReloadFailureAction::kResync;
  } else if (http_status == 503) {
    const std::int64_t shift =
        std::min(consecutive_unavailable_, kBackoffMaxShift);
    ++consecutive_unavailable_;
    failure.action = HlsReloadFailureAction::kRetryWithBackoff;
    failure.delay =
        std::min(kBackoffBase * (std::int64_t{1} << shift), kBackoffCap);
  }
  return failure;
}

void HlsDeliveryState::ForceFullReload() {
  force_full_ = true;
  last_request_delta_ = false;
}

void HlsDeliveryState::OnTransportFailure() {
  if (last_request_blocking_ || last_request_delta_) {
    force_full_ = true;
  }
  last_request_delta_ = false;
  last_request_blocking_ = false;
}

HlsReloadFailure HlsDeliveryState::OnBlockingTimeout() {
  HlsReloadFailure failure;
  last_request_delta_ = false;
  last_request_blocking_ = false;
  force_full_ = true;
  failure.action = HlsReloadFailureAction::kResync;
  return failure;
}

}
