#ifndef PENUMBRA_PROTOCOL_AMF0_H_
#define PENUMBRA_PROTOCOL_AMF0_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace penumbra::protocol {

inline constexpr int kMaxAmf0Depth = 16;
inline constexpr std::size_t kMaxAmf0Elements = 4096;

struct Amf0Property;

struct Amf0Value {
  enum class Type {
    kNumber,
    kBoolean,
    kString,
    kObject,
    kNull,
    kUndefined,
    kEcmaArray,
    kStrictArray,
    kDate,
  };

  Type type = Type::kNull;
  double number = 0.0;
  bool boolean = false;
  std::string text;
  std::vector<Amf0Property> properties;
  std::vector<Amf0Value> elements;

  [[nodiscard]] static Amf0Value Number(double value);
  [[nodiscard]] static Amf0Value Boolean(bool value);
  [[nodiscard]] static Amf0Value String(std::string_view value);
  [[nodiscard]] static Amf0Value Null();
  [[nodiscard]] static Amf0Value Object(std::vector<Amf0Property> properties);
  [[nodiscard]] static Amf0Value StrictArray(std::vector<Amf0Value> elements);

  [[nodiscard]] const Amf0Value* Find(std::string_view name) const;
  [[nodiscard]] std::optional<std::string_view> FindString(
      std::string_view name) const;
};

struct Amf0Property {
  std::string name;
  Amf0Value value;
};

[[nodiscard]] std::optional<Amf0Value> ReadAmf0Value(
    std::span<const uint8_t>& input);

[[nodiscard]] std::vector<Amf0Value> ReadAmf0Values(
    std::span<const uint8_t> input, bool* complete = nullptr);

bool WriteAmf0Value(const Amf0Value& value, std::vector<uint8_t>& output);

}

#endif
