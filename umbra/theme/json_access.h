#ifndef UMBRA_THEME_JSON_ACCESS_H_
#define UMBRA_THEME_JSON_ACCESS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "umbra/base/json.h"

namespace umbra::theme {

[[nodiscard]] inline const base::JsonValue::Object* AsObject(
    const base::JsonValue* value) {
  return value == nullptr ? nullptr
                          : std::get_if<base::JsonValue::Object>(&value->value);
}

[[nodiscard]] inline const base::JsonValue::Array* AsArray(
    const base::JsonValue* value) {
  return value == nullptr ? nullptr
                          : std::get_if<base::JsonValue::Array>(&value->value);
}

[[nodiscard]] inline const std::string* AsString(const base::JsonValue* value) {
  return value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
}

[[nodiscard]] inline std::optional<bool> AsBool(const base::JsonValue* value) {
  const bool* flag =
      value == nullptr ? nullptr : std::get_if<bool>(&value->value);
  return flag == nullptr ? std::nullopt : std::optional<bool>(*flag);
}

[[nodiscard]] inline std::optional<double> AsNumber(
    const base::JsonValue* value) {
  const base::JsonNumber* number =
      value == nullptr ? nullptr : std::get_if<base::JsonNumber>(&value->value);
  return number == nullptr ? std::nullopt : number->AsDouble();
}

[[nodiscard]] inline std::optional<int64_t> AsInteger(
    const base::JsonValue* value) {
  const base::JsonNumber* number =
      value == nullptr ? nullptr : std::get_if<base::JsonNumber>(&value->value);
  return number == nullptr ? std::nullopt : number->AsInt64();
}

[[nodiscard]] inline const base::JsonValue* Member(
    const base::JsonValue::Object& object, std::string_view key) {
  for (const base::JsonMember& member : object) {
    if (member.key == key) {
      return &member.value;
    }
  }
  return nullptr;
}

[[nodiscard]] inline std::string EscapePointerToken(std::string_view key) {
  std::string result;
  for (const char value : key) {
    if (value == '~') {
      result.append("~0");
    } else if (value == '/') {
      result.append("~1");
    } else {
      result.push_back(value);
    }
  }
  return result;
}

[[nodiscard]] inline std::string Child(std::string_view pointer,
                                       std::string_view key) {
  std::string result(pointer);
  result.push_back('/');
  result.append(EscapePointerToken(key));
  return result;
}

[[nodiscard]] inline std::string Child(std::string_view pointer, size_t index) {
  std::string result(pointer);
  result.push_back('/');
  result.append(std::to_string(index));
  return result;
}

}

#endif
