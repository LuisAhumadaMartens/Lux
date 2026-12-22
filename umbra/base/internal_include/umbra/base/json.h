#ifndef UMBRA_BASE_JSON_H_
#define UMBRA_BASE_JSON_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace umbra::base {

struct JsonLimits {
  size_t max_nesting = 32;
  size_t max_entries = 4096;
};

class JsonNumber {
 public:
  JsonNumber() = default;

  [[nodiscard]] static std::optional<JsonNumber> Consume(
      std::string_view& input);
  [[nodiscard]] static std::optional<JsonNumber> FromLiteral(
      std::string_view literal);

  [[nodiscard]] std::optional<int64_t> AsInt64() const;
  [[nodiscard]] std::optional<double> AsDouble() const;
  [[nodiscard]] absl::StatusOr<std::string> Canonical() const;

 private:
  std::string literal_ = "0";
};

struct JsonMember;

struct JsonValue {
  using Object = std::vector<JsonMember>;
  using Array = std::vector<JsonValue>;

  std::variant<std::nullptr_t, bool, JsonNumber, std::string, Object, Array>
      value;

  [[nodiscard]] const JsonValue* Find(std::string_view key) const;
};

struct JsonMember {
  std::string key;
  JsonValue value;
};

[[nodiscard]] bool IsValidUtf8(std::string_view text);

[[nodiscard]] absl::StatusOr<JsonValue> ParseJson(std::string_view text,
                                                  const JsonLimits& limits);

[[nodiscard]] absl::StatusOr<std::string> SerializeCanonicalJson(
    const JsonValue& value);

}

#endif
