#include "penumbra/protocol/amf0.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace penumbra::protocol {
namespace {

constexpr uint8_t kNumberMarker = 0x00;
constexpr uint8_t kBooleanMarker = 0x01;
constexpr uint8_t kStringMarker = 0x02;
constexpr uint8_t kObjectMarker = 0x03;
constexpr uint8_t kNullMarker = 0x05;
constexpr uint8_t kUndefinedMarker = 0x06;
constexpr uint8_t kEcmaArrayMarker = 0x08;
constexpr uint8_t kObjectEndMarker = 0x09;
constexpr uint8_t kStrictArrayMarker = 0x0A;
constexpr uint8_t kDateMarker = 0x0B;
constexpr uint8_t kLongStringMarker = 0x0C;
constexpr std::size_t kMaxShortString = 0xFFFF;

class Reader {
 public:
  explicit Reader(std::span<const uint8_t> input) : input_(input) {}

  [[nodiscard]] std::span<const uint8_t> Rest() const { return input_; }
  [[nodiscard]] std::size_t Remaining() const { return input_.size(); }

  std::optional<uint8_t> U8() {
    if (input_.empty()) {
      return std::nullopt;
    }
    const uint8_t value = input_[0];
    input_ = input_.subspan(1);
    return value;
  }

  std::optional<uint16_t> U16() {
    if (input_.size() < 2) {
      return std::nullopt;
    }
    const auto value = static_cast<uint16_t>((input_[0] << 8) | input_[1]);
    input_ = input_.subspan(2);
    return value;
  }

  std::optional<uint32_t> U32() {
    if (input_.size() < 4) {
      return std::nullopt;
    }
    const uint32_t value = (static_cast<uint32_t>(input_[0]) << 24) |
                           (static_cast<uint32_t>(input_[1]) << 16) |
                           (static_cast<uint32_t>(input_[2]) << 8) |
                           static_cast<uint32_t>(input_[3]);
    input_ = input_.subspan(4);
    return value;
  }

  std::optional<uint64_t> U64() {
    if (input_.size() < 8) {
      return std::nullopt;
    }
    uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
      value = (value << 8) | input_[i];
    }
    input_ = input_.subspan(8);
    return value;
  }

  std::optional<std::string> Text(std::size_t length) {
    if (input_.size() < length) {
      return std::nullopt;
    }
    std::string text(reinterpret_cast<const char*>(input_.data()), length);
    input_ = input_.subspan(length);
    return text;
  }

 private:
  std::span<const uint8_t> input_;
};

std::optional<Amf0Value> ReadValue(Reader& reader, int depth);

std::optional<std::vector<Amf0Property>> ReadProperties(
    Reader& reader, int depth, std::optional<uint32_t> declared_count) {
  std::vector<Amf0Property> properties;
  while (true) {
    const std::optional<uint16_t> name_length = reader.U16();
    if (!name_length.has_value()) {
      return std::nullopt;
    }
    if (*name_length == 0) {
      if (reader.Remaining() > 0 && reader.Rest()[0] == kObjectEndMarker) {
        static_cast<void>(reader.U8());
        return properties;
      }
      if (declared_count.has_value() && properties.size() >= *declared_count &&
          reader.Remaining() == 0) {
        return properties;
      }
    }
    std::optional<std::string> name = reader.Text(*name_length);
    if (!name.has_value() || properties.size() >= kMaxAmf0Elements) {
      return std::nullopt;
    }
    std::optional<Amf0Value> value = ReadValue(reader, depth + 1);
    if (!value.has_value()) {
      return std::nullopt;
    }
    properties.push_back(
        {.name = *std::move(name), .value = *std::move(value)});
  }
}

std::optional<Amf0Value> ReadNumberValue(Reader& reader) {
  const std::optional<uint64_t> bits = reader.U64();
  if (!bits.has_value()) {
    return std::nullopt;
  }
  Amf0Value value;
  value.type = Amf0Value::Type::kNumber;
  value.number = std::bit_cast<double>(*bits);
  return value;
}

std::optional<Amf0Value> ReadBooleanValue(Reader& reader) {
  const std::optional<uint8_t> flag = reader.U8();
  if (!flag.has_value()) {
    return std::nullopt;
  }
  Amf0Value value;
  value.type = Amf0Value::Type::kBoolean;
  value.boolean = *flag != 0;
  return value;
}

std::optional<Amf0Value> ReadStringValue(Reader& reader, bool long_form) {
  std::optional<uint32_t> length;
  if (long_form) {
    length = reader.U32();
  } else {
    const std::optional<uint16_t> short_length = reader.U16();
    if (short_length.has_value()) {
      length = *short_length;
    }
  }
  if (!length.has_value()) {
    return std::nullopt;
  }
  std::optional<std::string> text = reader.Text(*length);
  if (!text.has_value()) {
    return std::nullopt;
  }
  Amf0Value value;
  value.type = Amf0Value::Type::kString;
  value.text = *std::move(text);
  return value;
}

std::optional<Amf0Value> ReadObjectValue(Reader& reader, int depth,
                                         Amf0Value::Type type) {
  std::optional<uint32_t> count;
  if (type == Amf0Value::Type::kEcmaArray) {
    count = reader.U32();
    if (!count.has_value()) {
      return std::nullopt;
    }
  }
  std::optional<std::vector<Amf0Property>> properties =
      ReadProperties(reader, depth, count);
  if (!properties.has_value()) {
    return std::nullopt;
  }
  Amf0Value value;
  value.type = type;
  value.properties = *std::move(properties);
  return value;
}

std::optional<Amf0Value> ReadStrictArrayValue(Reader& reader, int depth) {
  const std::optional<uint32_t> count = reader.U32();
  if (!count.has_value() || *count > kMaxAmf0Elements ||
      *count > reader.Remaining()) {
    return std::nullopt;
  }
  Amf0Value value;
  value.type = Amf0Value::Type::kStrictArray;
  for (uint32_t i = 0; i < *count; ++i) {
    std::optional<Amf0Value> element = ReadValue(reader, depth + 1);
    if (!element.has_value()) {
      return std::nullopt;
    }
    value.elements.push_back(*std::move(element));
  }
  return value;
}

std::optional<Amf0Value> ReadDateValue(Reader& reader) {
  const std::optional<uint64_t> bits = reader.U64();
  const std::optional<uint16_t> zone = reader.U16();
  if (!bits.has_value() || !zone.has_value()) {
    return std::nullopt;
  }
  Amf0Value value;
  value.type = Amf0Value::Type::kDate;
  value.number = std::bit_cast<double>(*bits);
  return value;
}

std::optional<Amf0Value> ReadValue(Reader& reader, int depth) {
  if (depth > kMaxAmf0Depth) {
    return std::nullopt;
  }
  const std::optional<uint8_t> marker = reader.U8();
  if (!marker.has_value()) {
    return std::nullopt;
  }
  switch (*marker) {
    case kNumberMarker:
      return ReadNumberValue(reader);
    case kBooleanMarker:
      return ReadBooleanValue(reader);
    case kStringMarker:
      return ReadStringValue(reader, false);
    case kLongStringMarker:
      return ReadStringValue(reader, true);
    case kObjectMarker:
      return ReadObjectValue(reader, depth, Amf0Value::Type::kObject);
    case kEcmaArrayMarker:
      return ReadObjectValue(reader, depth, Amf0Value::Type::kEcmaArray);
    case kStrictArrayMarker:
      return ReadStrictArrayValue(reader, depth);
    case kDateMarker:
      return ReadDateValue(reader);
    case kNullMarker:
      return Amf0Value::Null();
    case kUndefinedMarker: {
      Amf0Value value;
      value.type = Amf0Value::Type::kUndefined;
      return value;
    }
    default:
      return std::nullopt;
  }
}

void PutU16(std::vector<uint8_t>& output, std::size_t value) {
  output.push_back(static_cast<uint8_t>(value >> 8));
  output.push_back(static_cast<uint8_t>(value));
}

void PutU32(std::vector<uint8_t>& output, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    output.push_back(static_cast<uint8_t>(value >> shift));
  }
}

void PutU64(std::vector<uint8_t>& output, uint64_t value) {
  for (int shift = 56; shift >= 0; shift -= 8) {
    output.push_back(static_cast<uint8_t>(value >> shift));
  }
}

void PutText(std::vector<uint8_t>& output, std::string_view text) {
  output.insert(output.end(), text.begin(), text.end());
}

bool WriteProperties(const std::vector<Amf0Property>& properties,
                     std::vector<uint8_t>& output, int depth);

bool WriteValue(const Amf0Value& value, std::vector<uint8_t>& output,
                int depth) {
  if (depth > kMaxAmf0Depth) {
    return false;
  }
  switch (value.type) {
    case Amf0Value::Type::kNumber:
      output.push_back(kNumberMarker);
      PutU64(output, std::bit_cast<uint64_t>(value.number));
      return true;
    case Amf0Value::Type::kBoolean:
      output.push_back(kBooleanMarker);
      output.push_back(value.boolean ? 1 : 0);
      return true;
    case Amf0Value::Type::kString:
      if (value.text.size() > kMaxShortString) {
        output.push_back(kLongStringMarker);
        PutU32(output, static_cast<uint32_t>(value.text.size()));
      } else {
        output.push_back(kStringMarker);
        PutU16(output, value.text.size());
      }
      PutText(output, value.text);
      return true;
    case Amf0Value::Type::kObject:
      output.push_back(kObjectMarker);
      return WriteProperties(value.properties, output, depth);
    case Amf0Value::Type::kNull:
      output.push_back(kNullMarker);
      return true;
    case Amf0Value::Type::kUndefined:
      output.push_back(kUndefinedMarker);
      return true;
    case Amf0Value::Type::kEcmaArray:
      output.push_back(kEcmaArrayMarker);
      PutU32(output, static_cast<uint32_t>(value.properties.size()));
      return WriteProperties(value.properties, output, depth);
    case Amf0Value::Type::kStrictArray:
      output.push_back(kStrictArrayMarker);
      PutU32(output, static_cast<uint32_t>(value.elements.size()));
      for (const Amf0Value& element : value.elements) {
        if (!WriteValue(element, output, depth + 1)) {
          return false;
        }
      }
      return true;
    case Amf0Value::Type::kDate:
      output.push_back(kDateMarker);
      PutU64(output, std::bit_cast<uint64_t>(value.number));
      PutU16(output, 0);
      return true;
  }
  return false;
}

bool WriteProperties(const std::vector<Amf0Property>& properties,
                     std::vector<uint8_t>& output, int depth) {
  for (const Amf0Property& property : properties) {
    if (property.name.size() > kMaxShortString) {
      return false;
    }
    PutU16(output, property.name.size());
    PutText(output, property.name);
    if (!WriteValue(property.value, output, depth + 1)) {
      return false;
    }
  }
  PutU16(output, 0);
  output.push_back(kObjectEndMarker);
  return true;
}

}

Amf0Value Amf0Value::Number(double value) {
  Amf0Value result;
  result.type = Type::kNumber;
  result.number = value;
  return result;
}

Amf0Value Amf0Value::Boolean(bool value) {
  Amf0Value result;
  result.type = Type::kBoolean;
  result.boolean = value;
  return result;
}

Amf0Value Amf0Value::String(std::string_view value) {
  Amf0Value result;
  result.type = Type::kString;
  result.text = std::string(value);
  return result;
}

Amf0Value Amf0Value::Null() { return {}; }

Amf0Value Amf0Value::Object(std::vector<Amf0Property> properties) {
  Amf0Value result;
  result.type = Type::kObject;
  result.properties = std::move(properties);
  return result;
}

Amf0Value Amf0Value::StrictArray(std::vector<Amf0Value> elements) {
  Amf0Value result;
  result.type = Type::kStrictArray;
  result.elements = std::move(elements);
  return result;
}

const Amf0Value* Amf0Value::Find(std::string_view name) const {
  for (const Amf0Property& property : properties) {
    if (property.name == name) {
      return &property.value;
    }
  }
  return nullptr;
}

std::optional<std::string_view> Amf0Value::FindString(
    std::string_view name) const {
  const Amf0Value* found = Find(name);
  if (found == nullptr || found->type != Type::kString) {
    return std::nullopt;
  }
  return std::string_view(found->text);
}

std::optional<Amf0Value> ReadAmf0Value(std::span<const uint8_t>& input) {
  Reader reader(input);
  std::optional<Amf0Value> value = ReadValue(reader, 0);
  if (value.has_value()) {
    input = reader.Rest();
  }
  return value;
}

std::vector<Amf0Value> ReadAmf0Values(std::span<const uint8_t> input,
                                      bool* complete) {
  std::vector<Amf0Value> values;
  while (!input.empty() && values.size() < kMaxAmf0Elements) {
    std::optional<Amf0Value> value = ReadAmf0Value(input);
    if (!value.has_value()) {
      if (complete != nullptr) {
        *complete = false;
      }
      return values;
    }
    values.push_back(*std::move(value));
  }
  if (complete != nullptr) {
    *complete = input.empty();
  }
  return values;
}

bool WriteAmf0Value(const Amf0Value& value, std::vector<uint8_t>& output) {
  const std::size_t start = output.size();
  if (!WriteValue(value, output, 0)) {
    output.resize(start);
    return false;
  }
  return true;
}

}
