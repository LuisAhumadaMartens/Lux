#include "umbra/theme/contract.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract_json.h"

namespace umbra::theme {
namespace {

class ContractReader {
 public:
  explicit ContractReader(const base::JsonValue* root) : root_(root) {}

  absl::StatusOr<Contract> Read() {
    Contract contract;
    const base::JsonValue::Object* top = AsObject(root_);
    if (top == nullptr) {
      return absl::InvalidArgumentError("the contract is not an object");
    }
    contract.version = Integer(Member(*top, "contract"), "contract");
    contract.format = Integer(Member(*top, "format"), "format");
    contract.schemes = Strings(Member(*top, "schemes"), "schemes");
    const auto& menu = Object(Member(*top, "settingsMenu"), "settingsMenu");
    contract.settings_menu_styles =
        Strings(Member(menu, "styles"), "settingsMenu.styles");
    contract.default_settings_menu =
        String(Member(menu, "default"), "settingsMenu.default");
    if (!contract.settings_menu_styles.contains(
            contract.default_settings_menu)) {
      Fail("settingsMenu.default");
    }
    if (contract.version >= 3) {
      contract.card_styles = Strings(Member(*top, "cardStyles"), "cardStyles");
    }
    const auto& statistics = Object(Member(*top, "statistics"), "statistics");
    contract.statistics_surfaces =
        Strings(Member(statistics, "surfaces"), "statistics.surfaces");
    ReadTokens(*top, contract);
    ReadIcons(*top, contract);
    ReadControls(*top, contract);
    ReadLayout(*top, contract);
    ReadSettings(*top, contract);
    ReadFilters(*top, contract);
    ReadAnimations(*top, contract);
    if (!error_.empty()) {
      return absl::InvalidArgumentError(error_);
    }
    return contract;
  }

 private:
  void Fail(std::string_view where) {
    if (error_.empty()) {
      error_ = absl::StrCat("the contract has a malformed member ", where);
    }
  }

  const base::JsonValue::Object& Object(const base::JsonValue* value,
                                        std::string_view where) {
    static const base::JsonValue::Object kEmpty;
    const base::JsonValue::Object* object = AsObject(value);
    if (object == nullptr) {
      Fail(where);
      return kEmpty;
    }
    return *object;
  }

  const base::JsonValue::Array& Array(const base::JsonValue* value,
                                      std::string_view where) {
    static const base::JsonValue::Array kEmpty;
    const base::JsonValue::Array* array = AsArray(value);
    if (array == nullptr) {
      Fail(where);
      return kEmpty;
    }
    return *array;
  }

  std::string OptionalString(const base::JsonValue::Object& object,
                             std::string_view key) {
    const base::JsonValue* value = Member(object, key);
    return value == nullptr ? std::string() : String(value, key);
  }

  ContrastPair ReadPair(const base::JsonValue& item) {
    const base::JsonValue::Object& body = Object(&item, "contrastPairs");
    return ContrastPair{.foreground = OptionalString(body, "foreground"),
                        .background = OptionalString(body, "background"),
                        .backdrop = OptionalString(body, "backdrop"),
                        .role = OptionalString(body, "role"),
                        .font_size = OptionalString(body, "fontSize"),
                        .font_weight = OptionalString(body, "fontWeight")};
  }

  int64_t Integer(const base::JsonValue* value, std::string_view where) {
    const std::optional<int64_t> number = AsInteger(value);
    if (!number.has_value()) {
      Fail(where);
      return 0;
    }
    return *number;
  }

  double Number(const base::JsonValue* value, std::string_view where) {
    const std::optional<double> number = AsNumber(value);
    if (!number.has_value()) {
      Fail(where);
      return 0;
    }
    return *number;
  }

  std::string String(const base::JsonValue* value, std::string_view where) {
    const std::string* text = AsString(value);
    if (text == nullptr) {
      Fail(where);
      return {};
    }
    return *text;
  }

  std::vector<std::string> StringList(const base::JsonValue* value,
                                      std::string_view where) {
    std::vector<std::string> result;
    const base::JsonValue::Array* array = AsArray(value);
    if (array == nullptr) {
      Fail(where);
      return result;
    }
    for (const base::JsonValue& item : *array) {
      result.push_back(String(&item, where));
    }
    return result;
  }

  std::set<std::string> Strings(const base::JsonValue* value,
                                std::string_view where) {
    std::vector<std::string> list = StringList(value, where);
    return {list.begin(), list.end()};
  }

  void ReadTokens(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& tokens =
        Object(Member(top, "tokens"), "tokens");
    for (const base::JsonMember& token :
         Object(Member(tokens, "semantic"), "tokens.semantic")) {
      contract.semantic_tokens[token.key] = String(&token.value, token.key);
    }
    for (const base::JsonMember& token :
         Object(Member(tokens, "component"), "tokens.component")) {
      contract.component_tokens[token.key] = String(&token.value, token.key);
    }
    const base::JsonValue::Object& metadata =
        Object(Member(top, "tokenMetadata"), "tokenMetadata");
    for (const base::JsonMember& entry : metadata) {
      const base::JsonValue::Object& body = Object(&entry.value, entry.key);
      if (const base::JsonValue* alias = Member(body, "defaultAlias")) {
        contract.component_defaults[entry.key] = String(alias, entry.key);
      }
    }
    for (const base::JsonValue& item :
         Array(Member(top, "contrastPairs"), "contrastPairs")) {
      contract.contrast_pairs.push_back(ReadPair(item));
    }
    for (const base::JsonMember& axis :
         Object(Member(top, "tokenContexts"), "tokenContexts")) {
      contract.token_contexts[axis.key] = Strings(&axis.value, axis.key);
    }
  }

  void ReadIcons(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& icons =
        Object(Member(top, "icons"), "icons");
    contract.replaceable_icons =
        Strings(Member(icons, "replaceable"), "icons.replaceable");
    if (const base::JsonValue* introduction = Member(icons, "introduced")) {
      for (const base::JsonMember& icon :
           Object(introduction, "icons.introduced")) {
        const int64_t version = Integer(&icon.value, icon.key);
        if (!contract.replaceable_icons.contains(icon.key) || version < 2 ||
            version > contract.version) {
          Fail(icon.key);
        }
        contract.icon_introduction.emplace(icon.key, version);
      }
    }
    contract.route_icons = Strings(Member(icons, "route"), "icons.route");
    const base::JsonValue::Object& route =
        Object(Member(top, "routeControls"), "routeControls");
    contract.route_properties =
        Strings(Member(route, "properties"), "routeControls.properties");
  }

  void ReadControls(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& controls =
        Object(Member(top, "controls"), "controls");
    contract.placeable_controls =
        Strings(Member(controls, "placeable"), "controls.placeable");
    contract.unplaceable_controls =
        Strings(Member(controls, "unplaceable"), "controls.unplaceable");
  }

  void ReadLayout(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& layout =
        Object(Member(top, "layout"), "layout");
    contract.layout_classes =
        Strings(Member(layout, "classes"), "layout.classes");
    contract.layout_slots = StringList(Member(layout, "slots"), "layout.slots");
    contract.layout_regions =
        Strings(Member(layout, "regions"), "layout.regions");
    contract.layout_items = Strings(Member(layout, "items"), "layout.items");
    contract.growing_items =
        Strings(Member(layout, "growingItems"), "layout.growingItems");
    const base::JsonValue::Object& limits =
        Object(Member(layout, "limits"), "layout.limits");
    contract.max_layouts = Integer(Member(limits, "layouts"), "layout.limits");
    contract.max_rows = Integer(Member(limits, "rows"), "layout.limits");
    contract.max_items_per_row =
        Integer(Member(limits, "itemsPerRow"), "layout.limits");
    contract.max_controls_per_slot =
        Integer(Member(limits, "controlsPerSlot"), "layout.limits");
  }

  void ReadSettings(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& settings =
        Object(Member(top, "settings"), "settings");
    for (const base::JsonMember& setting :
         Object(Member(settings, "themeable"), "settings.themeable")) {
      const std::string requirement = String(&setting.value, setting.key);
      if (requirement != "required" && requirement != "optional") {
        Fail(setting.key);
      }
      contract.themeable_settings[setting.key] = requirement == "required";
    }
    for (const base::JsonMember& member :
         Object(Member(settings, "members"), "settings.members")) {
      contract.member_settings[member.key] = String(&member.value, member.key);
    }
    contract.never_themeable_settings =
        Strings(Member(settings, "neverThemeable"), "settings.neverThemeable");
  }

  void ReadFilters(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& filters =
        Object(Member(top, "filters"), "filters");
    const base::JsonValue::Object& limits =
        Object(Member(filters, "limits"), "filters.limits");
    contract.max_filter_operations =
        Integer(Member(limits, "operations"), "filters.limits");
    contract.max_effect_fallback_operations =
        Integer(Member(limits, "effectFallbackOperations"), "filters.limits");
    for (const base::JsonMember& operation :
         Object(Member(filters, "operations"), "filters.operations")) {
      const base::JsonValue::Object& body =
          Object(&operation.value, operation.key);
      FilterOperation parsed;
      parsed.first_only =
          String(Member(body, "position"), operation.key) == "first";
      for (const base::JsonMember& parameter :
           Object(Member(body, "parameters"), operation.key)) {
        const base::JsonValue::Object& range =
            Object(&parameter.value, parameter.key);
        FilterParameter value;
        if (const base::JsonValue* type = Member(range, "type")) {
          value.is_colour = String(type, parameter.key) == "colour";
        } else {
          value.minimum = Number(Member(range, "minimum"), parameter.key);
          value.maximum = Number(Member(range, "maximum"), parameter.key);
        }
        parsed.parameters[parameter.key] = value;
      }
      contract.filter_operations[operation.key] = std::move(parsed);
    }
  }

  void ReadAnimations(const base::JsonValue::Object& top, Contract& contract) {
    const base::JsonValue::Object& animations =
        Object(Member(top, "animations"), "animations");
    const base::JsonValue::Object& limits =
        Object(Member(animations, "limits"), "animations.limits");
    contract.max_transition_ms =
        Integer(Member(limits, "transitionMs"), "animations.limits");
    contract.max_delay_ms =
        Integer(Member(limits, "delayMs"), "animations.limits");
    contract.loop_min_ms =
        Integer(Member(limits, "loopMinMs"), "animations.limits");
    contract.loop_max_ms =
        Integer(Member(limits, "loopMaxMs"), "animations.limits");
    contract.reduced_transition_ms =
        Integer(Member(limits, "reducedTransitionMs"), "animations.limits");
    contract.reduced_loop_min_ms =
        Integer(Member(limits, "reducedLoopMinMs"), "animations.limits");
    contract.max_keyframes =
        Integer(Member(limits, "keyframes"), "animations.limits");
    contract.max_tracks =
        Integer(Member(limits, "tracks"), "animations.limits");
    contract.max_stagger_ms =
        Integer(Member(limits, "staggerMs"), "animations.limits");
    contract.animation_properties =
        Strings(Member(animations, "properties"), "animations.properties");
    contract.reduced_animation_properties =
        Strings(Member(animations, "reducedProperties"),
                "animations.reducedProperties");
    contract.tv_animation_contract =
        Integer(Member(animations, "tvContract"), "animations.tvContract");
    for (const base::JsonMember& slot :
         Object(Member(animations, "slots"), "animations.slots")) {
      const base::JsonValue::Object& body = Object(&slot.value, slot.key);
      AnimationSlot parsed;
      parsed.is_loop = String(Member(body, "kind"), slot.key) == "loop";
      if (const base::JsonValue* reduced = Member(body, "reduced")) {
        const std::optional<bool> allowed = AsBool(reduced);
        if (!allowed.has_value()) {
          Fail("animations.slots.reduced");
        } else {
          parsed.allows_reduced = *allowed;
        }
      }
      if (const base::JsonValue* tv = Member(body, "tv")) {
        const std::optional<bool> allowed = AsBool(tv);
        if (!allowed.has_value()) {
          Fail("animations.slots.tv");
        } else {
          parsed.allows_tv = *allowed;
        }
      }
      parsed.direction = String(Member(body, "direction"), slot.key);
      parsed.icons = StringList(Member(body, "icons"), slot.key);
      parsed.targets = Strings(Member(body, "targets"), slot.key);
      contract.animation_slots[slot.key] = std::move(parsed);
    }
  }

  const base::JsonValue* root_;
  std::string error_;
};

}

absl::StatusOr<Contract> ParseContract(std::string_view json) {
  absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      json, base::JsonLimits{.max_nesting = 32, .max_entries = 4096});
  if (!parsed.ok()) {
    return parsed.status();
  }
  return ContractReader(&*parsed).Read();
}

const Contract& EmbeddedContract() {
  static const Contract kContract = [] {
    absl::StatusOr<Contract> contract = ParseContract(EmbeddedContractJson());
    return contract.ok() ? std::move(*contract) : Contract();
  }();
  return kContract;
}

}
