#include "umbra/demux/flv_script.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace umbra::demux {
namespace {

constexpr uint8_t kAmfNumber = 0;
constexpr uint8_t kAmfBoolean = 1;
constexpr uint8_t kAmfString = 2;
constexpr uint8_t kAmfObject = 3;
constexpr uint8_t kAmfNull = 5;
constexpr uint8_t kAmfUndefined = 6;
constexpr uint8_t kAmfReference = 7;
constexpr uint8_t kAmfEcmaArray = 8;
constexpr uint8_t kAmfObjectEnd = 9;
constexpr uint8_t kAmfStrictArray = 10;
constexpr uint8_t kAmfDate = 11;
constexpr uint8_t kAmfLongString = 12;
constexpr uint8_t kAmfUnsupported = 13;
constexpr uint8_t kAmfXml = 15;
constexpr uint8_t kAmfTypedObject = 16;

constexpr int kMaxDepth = 8;
constexpr size_t kMaxKeyframes = size_t{1} << 20;
constexpr double kMaxSeconds = 1e9;
constexpr double kMaxFilePosition = 9007199254740992.0;
constexpr uint64_t kFirstTagPosition = 13;

class Cursor {
 public:
  explicit Cursor(std::span<const uint8_t> data) : data_(data) {}

  [[nodiscard]] size_t remaining() const { return data_.size() - position_; }

  [[nodiscard]] std::optional<uint8_t> U8() {
    if (remaining() < 1) {
      return std::nullopt;
    }
    return data_[position_++];
  }

  [[nodiscard]] std::optional<uint16_t> U16() {
    if (remaining() < 2) {
      return std::nullopt;
    }
    const auto value =
        static_cast<uint16_t>((data_[position_] << 8U) | data_[position_ + 1]);
    position_ += 2;
    return value;
  }

  [[nodiscard]] std::optional<uint32_t> U32() {
    if (remaining() < 4) {
      return std::nullopt;
    }
    uint32_t value = 0;
    for (size_t index = 0; index < 4; ++index) {
      value = (value << 8U) | data_[position_ + index];
    }
    position_ += 4;
    return value;
  }

  [[nodiscard]] std::optional<double> Double() {
    if (remaining() < 8) {
      return std::nullopt;
    }
    uint64_t bits = 0;
    for (size_t index = 0; index < 8; ++index) {
      bits = (bits << 8U) | data_[position_ + index];
    }
    position_ += 8;
    return std::bit_cast<double>(bits);
  }

  [[nodiscard]] bool Skip(size_t count) {
    if (remaining() < count) {
      return false;
    }
    position_ += count;
    return true;
  }

  [[nodiscard]] std::optional<std::string_view> Text(size_t length) {
    if (remaining() < length) {
      return std::nullopt;
    }
    const std::span<const uint8_t> bytes = data_.subspan(position_, length);
    position_ += length;
    return std::string_view(reinterpret_cast<const char*>(bytes.data()),
                            bytes.size());
  }

 private:
  std::span<const uint8_t> data_;
  size_t position_ = 0;
};

enum class Context : uint8_t { kRoot, kKeyframes };

class MetadataParser {
 public:
  explicit MetadataParser(std::span<const uint8_t> data) : cursor_(data) {}

  [[nodiscard]] std::optional<FlvMetadata> Parse() {
    const std::optional<uint8_t> name_marker = cursor_.U8();
    const std::optional<uint16_t> name_length = cursor_.U16();
    if (!name_marker.has_value() || *name_marker != kAmfString ||
        !name_length.has_value()) {
      return std::nullopt;
    }
    const std::optional<std::string_view> name = cursor_.Text(*name_length);
    if (!name.has_value() || *name != "onMetaData") {
      return std::nullopt;
    }
    const std::optional<uint8_t> marker = cursor_.U8();
    if (!marker.has_value()) {
      return std::nullopt;
    }
    static_cast<void>(ParseContainer(*marker, Context::kRoot, 0));
    FinishKeyframes();
    return std::move(metadata_);
  }

 private:
  [[nodiscard]] bool ParseContainer(uint8_t marker, Context context,
                                    int depth) {
    if (depth > kMaxDepth) {
      return false;
    }
    if (marker == kAmfEcmaArray && !cursor_.U32().has_value()) {
      return false;
    }
    if (marker != kAmfObject && marker != kAmfEcmaArray) {
      return false;
    }
    return ParseProperties(context, depth);
  }

  [[nodiscard]] bool ParseProperties(Context context, int depth) {
    while (true) {
      const std::optional<uint16_t> key_length = cursor_.U16();
      if (!key_length.has_value()) {
        return false;
      }
      if (*key_length == 0) {
        const std::optional<uint8_t> end = cursor_.U8();
        return end.has_value() && *end == kAmfObjectEnd;
      }
      const std::optional<std::string_view> key = cursor_.Text(*key_length);
      const std::optional<uint8_t> marker = cursor_.U8();
      if (!key.has_value() || !marker.has_value()) {
        return false;
      }
      if (!ParseMember(*key, *marker, context, depth)) {
        return false;
      }
    }
  }

  [[nodiscard]] bool ParseMember(std::string_view key, uint8_t marker,
                                 Context context, int depth) {
    if (context == Context::kRoot) {
      if (marker == kAmfNumber &&
          (key == "duration" || key == "width" || key == "height")) {
        return ReadScalar(key);
      }
      if (key == "keyframes" &&
          (marker == kAmfObject || marker == kAmfEcmaArray)) {
        return ParseContainer(marker, Context::kKeyframes, depth + 1);
      }
    } else if (marker == kAmfStrictArray) {
      if (key == "times") {
        return ReadNumbers(times_);
      }
      if (key == "filepositions") {
        return ReadNumbers(positions_);
      }
    }
    return SkipValue(marker, depth + 1);
  }

  [[nodiscard]] bool ReadScalar(std::string_view key) {
    const std::optional<double> value = cursor_.Double();
    if (!value.has_value()) {
      return false;
    }
    if (!std::isfinite(*value) || *value <= 0) {
      return true;
    }
    if (key == "duration") {
      if (*value < kMaxSeconds) {
        metadata_.duration_ms = std::llround(*value * 1000.0);
      }
    } else if (*value <= 65535.0) {
      (key == "width" ? metadata_.width : metadata_.height) =
          static_cast<int32_t>(std::lround(*value));
    }
    return true;
  }

  [[nodiscard]] bool ReadNumbers(std::vector<double>& destination) {
    const std::optional<uint32_t> count = cursor_.U32();
    if (!count.has_value() || *count > cursor_.remaining() / 9) {
      return false;
    }
    destination.clear();
    const bool keep = *count <= kMaxKeyframes;
    for (uint32_t index = 0; index < *count; ++index) {
      const std::optional<uint8_t> marker = cursor_.U8();
      if (!marker.has_value()) {
        return false;
      }
      if (*marker != kAmfNumber) {
        return false;
      }
      const std::optional<double> value = cursor_.Double();
      if (!value.has_value()) {
        return false;
      }
      if (keep) {
        destination.push_back(*value);
      }
    }
    return true;
  }

  [[nodiscard]] bool SkipProperties(int depth) {
    while (true) {
      const std::optional<uint16_t> key_length = cursor_.U16();
      if (!key_length.has_value()) {
        return false;
      }
      if (*key_length == 0) {
        const std::optional<uint8_t> end = cursor_.U8();
        return end.has_value() && *end == kAmfObjectEnd;
      }
      const std::optional<uint8_t> marker =
          cursor_.Skip(*key_length) ? cursor_.U8() : std::nullopt;
      if (!marker.has_value() || !SkipValue(*marker, depth)) {
        return false;
      }
    }
  }

  [[nodiscard]] bool SkipValue(uint8_t marker, int depth) {
    if (depth > kMaxDepth) {
      return false;
    }
    switch (marker) {
      case kAmfNumber:
        return cursor_.Skip(8);
      case kAmfBoolean:
        return cursor_.Skip(1);
      case kAmfString: {
        const std::optional<uint16_t> length = cursor_.U16();
        return length.has_value() && cursor_.Skip(*length);
      }
      case kAmfLongString:
      case kAmfXml: {
        const std::optional<uint32_t> length = cursor_.U32();
        return length.has_value() && cursor_.Skip(*length);
      }
      case kAmfNull:
      case kAmfUndefined:
      case kAmfUnsupported:
        return true;
      case kAmfReference:
        return cursor_.Skip(2);
      case kAmfDate:
        return cursor_.Skip(10);
      case kAmfObject:
        return SkipProperties(depth + 1);
      case kAmfEcmaArray:
        return cursor_.U32().has_value() && SkipProperties(depth + 1);
      case kAmfTypedObject: {
        const std::optional<uint16_t> length = cursor_.U16();
        return length.has_value() && cursor_.Skip(*length) &&
               SkipProperties(depth + 1);
      }
      case kAmfStrictArray: {
        const std::optional<uint32_t> count = cursor_.U32();
        if (!count.has_value() || *count > cursor_.remaining()) {
          return false;
        }
        for (uint32_t index = 0; index < *count; ++index) {
          const std::optional<uint8_t> element = cursor_.U8();
          if (!element.has_value() || !SkipValue(*element, depth + 1)) {
            return false;
          }
        }
        return true;
      }
      default:
        return false;
    }
  }

  void FinishKeyframes() {
    if (times_.empty() || times_.size() != positions_.size()) {
      return;
    }
    std::vector<FlvKeyframeEntry> entries;
    entries.reserve(times_.size());
    for (size_t index = 0; index < times_.size(); ++index) {
      const double time = times_[index];
      const double position = positions_[index];
      if (!std::isfinite(time) || time < 0 || time > kMaxSeconds ||
          !std::isfinite(position) || position < kFirstTagPosition ||
          position > kMaxFilePosition) {
        return;
      }
      const FlvKeyframeEntry entry = {
          .time_ms = std::llround(time * 1000.0),
          .file_position = static_cast<uint64_t>(position)};
      if (!entries.empty() &&
          (entry.time_ms < entries.back().time_ms ||
           entry.file_position <= entries.back().file_position)) {
        return;
      }
      entries.push_back(entry);
    }
    metadata_.keyframes = std::move(entries);
  }

  Cursor cursor_;
  FlvMetadata metadata_;
  std::vector<double> times_;
  std::vector<double> positions_;
};

}

std::optional<FlvMetadata> ParseFlvMetadata(
    std::span<const uint8_t> script_data) {
  return MetadataParser(script_data).Parse();
}

}
