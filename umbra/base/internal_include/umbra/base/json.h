#ifndef UMBRA_BASE_JSON_H_
#define UMBRA_BASE_JSON_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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

  [[nodiscard]] static std::optional<JsonNumber> FromLiteral(
      std::string_view literal);

  [[nodiscard]] std::optional<int64_t> AsInt64() const;
  [[nodiscard]] absl::StatusOr<std::string> Canonical() const;

 private:
  bool negative_ = false;
  bool integer_literal_ = true;
  bool out_of_range_ = false;
  std::string digits_;
  int64_t point_ = 0;
};

struct JsonValue {
  using Object = std::vector<std::pair<std::string, JsonValue>>;
  using Array = std::vector<JsonValue>;

  std::variant<std::nullptr_t, bool, JsonNumber, std::string, Object, Array>
      value;

  [[nodiscard]] const JsonValue* Find(std::string_view key) const;
};

[[nodiscard]] bool IsValidUtf8(std::string_view text);

[[nodiscard]] absl::StatusOr<JsonValue> ParseJson(std::string_view text,
                                                  const JsonLimits& limits);

[[nodiscard]] absl::StatusOr<std::string> SerializeCanonicalJson(
    const JsonValue& value);

}

#endif
