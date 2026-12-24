#include "umbra/theme/section_decode.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "json_access.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

constexpr base::JsonLimits kSectionLimits{.max_nesting = 32,
                                          .max_entries = 1U << 14U};

absl::Status Malformed() {
  return absl::InvalidArgumentError("A theme section is malformed");
}

absl::StatusOr<base::JsonValue> Parse(std::string_view body) {
  return base::ParseJson(body, kSectionLimits);
}

std::optional<Rgba> ReadColour(const base::JsonValue* value) {
  const base::JsonValue::Object* object = AsObject(value);
  if (object == nullptr) {
    return std::nullopt;
  }
  const std::optional<double> red = AsNumber(Member(*object, "red"));
  const std::optional<double> green = AsNumber(Member(*object, "green"));
  const std::optional<double> blue = AsNumber(Member(*object, "blue"));
  const std::optional<double> alpha = AsNumber(Member(*object, "alpha"));
  if (!red || !green || !blue || !alpha) {
    return std::nullopt;
  }
  return Rgba{.red = *red, .green = *green, .blue = *blue, .alpha = *alpha};
}

absl::StatusOr<ResolvedToken> ReadToken(const base::JsonValue& entry) {
  const base::JsonValue::Object* object = AsObject(&entry);
  if (object == nullptr) {
    return Malformed();
  }
  const std::string* type = AsString(Member(*object, "type"));
  const base::JsonValue* value = Member(*object, "value");
  if (type == nullptr || value == nullptr) {
    return Malformed();
  }
  ResolvedToken token{.type = *type, .value = *value, .colours = {}};
  if (*type == "color") {
    if (const std::optional<Rgba> colour = ReadColour(value)) {
      token.colours.push_back(*colour);
    }
  } else if (*type == "shadow") {
    if (const base::JsonValue::Array* layers = AsArray(value)) {
      for (const base::JsonValue& layer : *layers) {
        const base::JsonValue::Object* members = AsObject(&layer);
        const std::optional<Rgba> colour =
            members == nullptr ? std::nullopt
                               : ReadColour(Member(*members, "color"));
        if (!colour) {
          return Malformed();
        }
        token.colours.push_back(*colour);
      }
    }
  }
  return token;
}

bool ReadNumbers(const base::JsonValue::Array& items, size_t first,
                 SvgPoint& point) {
  const std::optional<double> x = AsNumber(&items[first]);
  const std::optional<double> y = AsNumber(&items[first + 1]);
  if (!x || !y) {
    return false;
  }
  point = SvgPoint{.x = *x, .y = *y};
  return true;
}

absl::StatusOr<SvgCommand> ReadCommand(const base::JsonValue& value) {
  const base::JsonValue::Array* items = AsArray(&value);
  if (items == nullptr || items->empty()) {
    return Malformed();
  }
  const std::string* op = AsString(&items->front());
  if (op == nullptr) {
    return Malformed();
  }
  SvgCommand command{
      .op = SvgOp::kClose, .end = {}, .control1 = {}, .control2 = {}};
  if (*op == "Z" && items->size() == 1) {
    return command;
  }
  if (*op == "C" && items->size() == 7) {
    command.op = SvgOp::kCubic;
    if (!ReadNumbers(*items, 1, command.control1) ||
        !ReadNumbers(*items, 3, command.control2) ||
        !ReadNumbers(*items, 5, command.end)) {
      return Malformed();
    }
    return command;
  }
  if ((*op == "M" || *op == "L") && items->size() == 3) {
    command.op = *op == "M" ? SvgOp::kMove : SvgOp::kLine;
    if (!ReadNumbers(*items, 1, command.end)) {
      return Malformed();
    }
    return command;
  }
  return Malformed();
}

absl::StatusOr<SvgNode> ReadNode(const base::JsonValue& value, size_t index) {
  const base::JsonValue::Object* object = AsObject(&value);
  if (object == nullptr) {
    return Malformed();
  }
  const std::string* element = AsString(Member(*object, "element"));
  const base::JsonValue* parent = Member(*object, "parent");
  const base::JsonValue::Object* attributes =
      AsObject(Member(*object, "attributes"));
  const base::JsonValue::Array* commands = AsArray(Member(*object, "commands"));
  if (element == nullptr || parent == nullptr || attributes == nullptr ||
      commands == nullptr || commands->size() > kMaxSvgCommands) {
    return Malformed();
  }
  SvgNode node{.element = *element,
               .attributes = {},
               .parent = std::nullopt,
               .commands = {}};
  if (const std::optional<int64_t> above = AsInteger(parent)) {
    if (*above < 0 || std::cmp_greater_equal(*above, index)) {
      return Malformed();
    }
    node.parent = static_cast<size_t>(*above);
  }
  for (const base::JsonMember& member : *attributes) {
    const std::string* text = AsString(&member.value);
    if (text == nullptr) {
      return Malformed();
    }
    node.attributes.emplace(member.key, *text);
  }
  node.commands.reserve(commands->size());
  for (const base::JsonValue& item : *commands) {
    absl::StatusOr<SvgCommand> command = ReadCommand(item);
    if (!command.ok()) {
      return command.status();
    }
    node.commands.push_back(*command);
  }
  return node;
}

absl::StatusOr<SvgIcon> ReadIcon(const base::JsonValue& value) {
  const base::JsonValue::Object* object = AsObject(&value);
  if (object == nullptr) {
    return Malformed();
  }
  const base::JsonValue::Array* view_box = AsArray(Member(*object, "view_box"));
  const base::JsonValue::Array* nodes = AsArray(Member(*object, "nodes"));
  SvgIcon icon{.view_box = {}, .nodes = {}};
  if (view_box == nullptr || nodes == nullptr ||
      view_box->size() != icon.view_box.size()) {
    return Malformed();
  }
  for (size_t side = 0; side < icon.view_box.size(); ++side) {
    const std::optional<double> number = AsNumber(&(*view_box)[side]);
    if (!number) {
      return Malformed();
    }
    icon.view_box.at(side) = *number;
  }
  icon.nodes.reserve(nodes->size());
  for (size_t index = 0; index < nodes->size(); ++index) {
    absl::StatusOr<SvgNode> node = ReadNode((*nodes)[index], index);
    if (!node.ok()) {
      return node.status();
    }
    icon.nodes.push_back(*std::move(node));
  }
  return icon;
}

}

absl::StatusOr<std::string> DecodeThemeId(std::string_view palette_body) {
  const absl::StatusOr<base::JsonValue> parsed = Parse(palette_body);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const base::JsonValue::Object* root = AsObject(&*parsed);
  const std::string* theme =
      root == nullptr ? nullptr : AsString(Member(*root, "theme"));
  if (theme == nullptr) {
    return Malformed();
  }
  return *theme;
}

absl::StatusOr<TokenMap> DecodeTokensSection(std::string_view body) {
  const absl::StatusOr<base::JsonValue> parsed = Parse(body);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const base::JsonValue::Object* root = AsObject(&*parsed);
  const base::JsonValue::Object* tokens =
      root == nullptr ? nullptr : AsObject(Member(*root, "tokens"));
  if (tokens == nullptr) {
    return Malformed();
  }
  TokenMap map;
  for (const base::JsonMember& member : *tokens) {
    absl::StatusOr<ResolvedToken> token = ReadToken(member.value);
    if (!token.ok()) {
      return token.status();
    }
    map.emplace(member.key, *std::move(token));
  }
  return map;
}

absl::StatusOr<IconMap> DecodeIconsSection(std::string_view body) {
  const absl::StatusOr<base::JsonValue> parsed = Parse(body);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const base::JsonValue::Object* root = AsObject(&*parsed);
  const base::JsonValue::Object* icons =
      root == nullptr ? nullptr : AsObject(Member(*root, "icons"));
  if (icons == nullptr) {
    return Malformed();
  }
  IconMap map;
  for (const base::JsonMember& member : *icons) {
    absl::StatusOr<SvgIcon> icon = ReadIcon(member.value);
    if (!icon.ok()) {
      return icon.status();
    }
    map.emplace(member.key, *std::move(icon));
  }
  return map;
}

}
