#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "resolver_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/video_filter.h"

namespace umbra::theme {
namespace {

constexpr std::string_view kEffect = "effect";

std::string Text(const base::JsonValue::Object& object, std::string_view key) {
  const std::string* text = AsString(Member(object, key));
  return text == nullptr ? std::string() : *text;
}

ResolvedFilterOperation ReadOperation(const base::JsonValue& value,
                                      const std::string& member,
                                      const ColourResolver& colour) {
  ResolvedFilterOperation operation;
  const base::JsonValue::Object* object = AsObject(&value);
  if (object == nullptr) {
    return operation;
  }
  operation.op = Text(*object, "op");
  for (const base::JsonMember& entry : *object) {
    if (entry.key == "op") {
      continue;
    }
    if (const std::optional<double> number = AsNumber(&entry.value)) {
      operation.parameters.emplace(entry.key, *number);
    } else if (const std::optional<Rgba> resolved =
                   colour(entry.value, absl::StrCat(member, ".", entry.key))) {
      operation.colours.emplace(entry.key, *resolved);
    }
  }
  return operation;
}

std::vector<ResolvedFilterOperation> ReadOperations(
    const base::JsonValue* value, const std::string& member,
    const ColourResolver& colour) {
  std::vector<ResolvedFilterOperation> operations;
  if (const base::JsonValue::Array* array = AsArray(value)) {
    for (const base::JsonValue& item : *array) {
      operations.push_back(ReadOperation(item, member, colour));
    }
  }
  return operations;
}

ResolvedFilterStack ReadStack(const base::JsonValue& value,
                              const std::string& member,
                              const ColourResolver& colour) {
  ResolvedFilterStack stack;
  const base::JsonValue::Array* items = AsArray(&value);
  const base::JsonValue::Object* effect = items != nullptr && items->size() == 1
                                              ? AsObject(&items->front())
                                              : nullptr;
  if (effect == nullptr || Text(*effect, "op") != kEffect) {
    stack.operations = ReadOperations(&value, member, colour);
    return stack;
  }
  stack.effect = Text(*effect, "name");
  if (const base::JsonValue::Object* parameters =
          AsObject(Member(*effect, "parameters"))) {
    for (const base::JsonMember& entry : *parameters) {
      stack.effect_parameters.emplace(entry.key,
                                      AsNumber(&entry.value).value_or(0));
    }
  }
  stack.operations =
      ReadOperations(Member(*effect, "fallback"), member, colour);
  return stack;
}

SurfaceKind KindNamed(std::string_view name) {
  if (name == "solid") {
    return SurfaceKind::kSolid;
  }
  if (name == "scrim") {
    return SurfaceKind::kScrim;
  }
  if (name == "glass") {
    return SurfaceKind::kGlass;
  }
  return SurfaceKind::kNone;
}

}

void ResolveSurfaces(const ThemeData& data, const ColourResolver& colour,
                     std::map<std::string, ResolvedFilterStack>& filters,
                     std::map<std::string, ResolvedSurface>& surfaces) {
  for (const base::JsonMember& entry : data.filters) {
    filters.emplace(
        entry.key,
        ReadStack(entry.value, absl::StrCat("filters.", entry.key), colour));
  }
  for (const base::JsonMember& entry : data.surfaces) {
    const base::JsonValue::Object* object = AsObject(&entry.value);
    if (object == nullptr) {
      continue;
    }
    ResolvedSurface surface;
    surface.kind = KindNamed(Text(*object, "kind"));
    const auto resolve = [&](std::string_view name) -> std::optional<Rgba> {
      const base::JsonValue* value = Member(*object, name);
      if (value == nullptr) {
        return std::nullopt;
      }
      return colour(*value, absl::StrCat("surfaces.", entry.key, ".", name));
    };
    surface.colour = resolve("color");
    surface.tint = resolve("tint");
    surface.fallback = resolve("fallback");
    surface.filter = Text(*object, "filter");
    surface.decoration = Text(*object, "decoration");
    surfaces.emplace(entry.key, std::move(surface));
  }
}

}
