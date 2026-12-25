#include "umbra/theme/token_value.h"

#include <string>

#include "json_access.h"
#include "umbra/base/json.h"

namespace umbra::theme {
namespace {

constexpr double kRemPixels = 16;
constexpr double kSecondMilliseconds = 1000;

}

double PixelsOf(const base::JsonValue* value) {
  const base::JsonValue::Object* object = AsObject(value);
  if (object == nullptr) {
    return AsNumber(value).value_or(0);
  }
  const double amount = AsNumber(Member(*object, "value")).value_or(0);
  const std::string* unit = AsString(Member(*object, "unit"));
  return unit != nullptr && *unit == "rem" ? amount * kRemPixels : amount;
}

double MillisecondsOf(const base::JsonValue* value) {
  const base::JsonValue::Object* object = AsObject(value);
  if (object == nullptr) {
    return AsNumber(value).value_or(0);
  }
  const double amount = AsNumber(Member(*object, "value")).value_or(0);
  const std::string* unit = AsString(Member(*object, "unit"));
  return unit != nullptr && *unit == "s" ? amount * kSecondMilliseconds
                                         : amount;
}

}
