#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/font_order.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

struct Token {
  std::string type;
  const base::JsonValue* value = nullptr;
  std::string file;
};

using TokenTable = std::map<std::string, Token>;

std::optional<std::string> AliasTarget(const base::JsonValue* value) {
  const std::string* text = AsString(value);
  if (text == nullptr || text->size() < 3 || text->front() != '{' ||
      text->back() != '}') {
    return std::nullopt;
  }
  return text->substr(1, text->size() - 2);
}

void Collect(const base::JsonValue::Object& group, const std::string& prefix,
             const std::string& inherited, const std::string& file,
             TokenTable& table) {
  std::string type = inherited;
  if (const std::string* declared = AsString(Member(group, "$type"))) {
    type = *declared;
  }
  for (const base::JsonMember& member : group) {
    if (member.key.starts_with('$')) {
      continue;
    }
    const base::JsonValue::Object* child = AsObject(&member.value);
    if (child == nullptr) {
      continue;
    }
    const std::string path =
        prefix.empty() ? member.key : absl::StrCat(prefix, ".", member.key);
    if (const base::JsonValue* value = Member(*child, "$value")) {
      std::string token_type = type;
      if (const std::string* declared = AsString(Member(*child, "$type"))) {
        token_type = *declared;
      }
      table[path] =
          Token{.type = std::move(token_type), .value = value, .file = file};
    } else {
      Collect(*child, path, type, file, table);
    }
  }
}

bool IsHexColour(std::string_view text) {
  if (text.empty() || text.front() != '#') {
    return false;
  }
  const size_t digits = text.size() - 1;
  return (digits == 3 || digits == 4 || digits == 6 || digits == 8) &&
         std::ranges::all_of(text.substr(1), [](char value) {
           return std::isxdigit(static_cast<unsigned char>(value)) != 0;
         });
}

bool IsDimensionLike(const base::JsonValue* value,
                     std::initializer_list<std::string_view> units,
                     std::optional<double> maximum) {
  const base::JsonValue::Object* object = AsObject(value);
  if (object == nullptr) {
    return false;
  }
  const std::optional<double> amount = AsNumber(Member(*object, "value"));
  const std::string* unit = AsString(Member(*object, "unit"));
  if (!amount.has_value() || unit == nullptr || *amount < 0 ||
      std::ranges::find(units, std::string_view(*unit)) == units.end()) {
    return false;
  }
  if (maximum.has_value()) {
    const double scale = *unit == "s" ? 1000.0 : 1.0;
    return *amount * scale <= *maximum;
  }
  return true;
}

bool IsShadowLayer(const base::JsonValue& value) {
  const base::JsonValue::Object* object = AsObject(&value);
  if (object == nullptr) {
    return false;
  }
  const base::JsonValue* colour = Member(*object, "color");
  if (colour == nullptr) {
    return false;
  }
  const std::string* text = AsString(colour);
  if (text != nullptr ? !IsHexColour(*text) && !AliasTarget(colour).has_value()
                      : !CheckColour(*colour)) {
    return false;
  }
  return std::ranges::all_of(
      std::initializer_list<std::string_view>{"offsetX", "offsetY", "blur",
                                              "spread"},
      [&](std::string_view name) {
        const base::JsonValue* member = Member(*object, name);
        if (member == nullptr) {
          return false;
        }
        if (AliasTarget(member).has_value()) {
          return true;
        }
        const base::JsonValue::Object* dimension = AsObject(member);
        return dimension != nullptr &&
               AsNumber(Member(*dimension, "value")).has_value() &&
               AsString(Member(*dimension, "unit")) != nullptr;
      });
}

using Problem = std::optional<std::string>;

Problem ColourProblem(const base::JsonValue* value) {
  const std::string* text = AsString(value);
  if (text != nullptr ? IsHexColour(*text)
                      : (value != nullptr && CheckColour(*value))) {
    return std::nullopt;
  }
  return std::string("a colour is a colour object or a hexadecimal string");
}

Problem NumberProblem(std::string_view path, const base::JsonValue* value) {
  const std::optional<double> number = AsNumber(value);
  if (!number.has_value()) {
    return std::string("a number is a finite JSON number");
  }
  if (path.starts_with("opacity.") && (*number < 0 || *number > 1)) {
    return std::string("an opacity is between 0 and 1");
  }
  if (path.starts_with("layer.") && *number < 0) {
    return std::string("a layer is not negative");
  }
  return std::nullopt;
}

Problem CubicBezierProblem(const base::JsonValue* value) {
  const base::JsonValue::Array* array = AsArray(value);
  std::vector<double> numbers;
  if (array != nullptr && array->size() == 4) {
    for (const base::JsonValue& item : *array) {
      if (const std::optional<double> number = AsNumber(&item)) {
        numbers.push_back(*number);
      }
    }
  }
  if (numbers.size() == 4 && numbers[0] >= 0 && numbers[0] <= 1 &&
      numbers[2] >= 0 && numbers[2] <= 1) {
    return std::nullopt;
  }
  return std::string(
      "a cubic Bezier is four numbers with abscissas from 0 to 1");
}

Problem FontWeightProblem(const base::JsonValue* value) {
  const std::optional<int64_t> weight = AsInteger(value);
  if (weight.has_value() && *weight >= 1 && *weight <= 1000) {
    return std::nullopt;
  }
  return std::string("a font weight is an integer from 1 to 1000");
}

Problem FontFamilyProblem(const base::JsonValue* value,
                          const std::set<std::string>& font_keys) {
  std::vector<std::string> entries;
  if (const std::string* single = AsString(value)) {
    entries.push_back(*single);
  } else if (const base::JsonValue::Array* array = AsArray(value)) {
    for (const base::JsonValue& item : *array) {
      const std::string* text = AsString(&item);
      if (text == nullptr) {
        return std::string("a font family is a list of names");
      }
      entries.push_back(*text);
    }
  } else {
    return std::string("a font family is a list of names");
  }
  return FontFamilyListProblem(entries, font_keys);
}

Problem ShadowProblem(const base::JsonValue* value) {
  const base::JsonValue::Array* array = AsArray(value);
  const bool layers = array != nullptr && !array->empty() &&
                      array->size() <= 8 &&
                      std::ranges::all_of(*array, IsShadowLayer);
  if (layers || (value != nullptr && IsShadowLayer(*value))) {
    return std::nullopt;
  }
  return std::string(
      "a shadow is a layer, or a list of up to eight layers, with a colour "
      "and four dimensions");
}

Problem ValueProblem(std::string_view path, std::string_view type,
                     const base::JsonValue* value, int64_t max_duration_ms,
                     const std::set<std::string>& font_keys) {
  if (AliasTarget(value).has_value()) {
    return std::nullopt;
  }
  if (type == "color") {
    return ColourProblem(value);
  }
  if (type == "dimension") {
    if (IsDimensionLike(value, {"px", "rem"}, std::nullopt)) {
      return std::nullopt;
    }
    return std::string(
        "a dimension is a non-negative value with the unit px or rem");
  }
  if (type == "duration") {
    if (IsDimensionLike(value, {"ms", "s"},
                        static_cast<double>(max_duration_ms))) {
      return std::nullopt;
    }
    return absl::StrCat("a duration is a non-negative value of at most ",
                        max_duration_ms, " ms with the unit ms or s");
  }
  if (type == "number") {
    return NumberProblem(path, value);
  }
  if (type == "cubicBezier") {
    return CubicBezierProblem(value);
  }
  if (type == "fontWeight") {
    return FontWeightProblem(value);
  }
  if (type == "fontFamily") {
    return FontFamilyProblem(value, font_keys);
  }
  if (type == "shadow") {
    return ShadowProblem(value);
  }
  return absl::StrCat("the type ", type, " is not part of the contract");
}

class TokenChecker {
 public:
  TokenChecker(ManifestContext& context,
               const base::JsonValue::Object& manifest)
      : context_(&context), manifest_(&manifest) {
    if (const base::JsonValue::Object* fonts =
            AsObject(Member(manifest, "fonts"))) {
      for (const base::JsonMember& font : *fonts) {
        font_keys_.insert(font.key);
      }
    }
  }

  void Run() {
    const base::JsonValue* tokens = Member(*manifest_, "tokens");
    if (tokens == nullptr) {
      return;
    }
    const base::JsonValue::Object* sources = AsObject(tokens);
    if (sources == nullptr) {
      context_->Error("theme.manifest.type", "/tokens",
                      "tokens must be an object");
      return;
    }
    const std::vector<std::string> base_files =
        ReadList(Member(*sources, "base"), "/tokens/base");
    if (Member(*sources, "base") == nullptr) {
      context_->Error("theme.manifest.required", "/tokens/base",
                      "the tokens section needs a base list");
    }
    ReadContexts(*sources);
    ReadOptions();
    for (const std::string& file : base_files) {
      LoadInto(file, base_table_);
    }
    CheckSemantic();
  }

 private:
  std::vector<std::string> ReadList(const base::JsonValue* value,
                                    const std::string& member) {
    std::vector<std::string> files;
    if (value == nullptr) {
      return files;
    }
    const base::JsonValue::Array* array = AsArray(value);
    if (array == nullptr || array->empty() || array->size() > 32) {
      context_->Error("theme.token.sources", member,
                      "a list of token files has one to 32 paths");
      return files;
    }
    for (size_t index = 0; index < array->size(); ++index) {
      const std::string* path = AsString(&(*array)[index]);
      const std::string item = Child(member, index);
      if (path == nullptr || !path->ends_with(".tokens.json")) {
        context_->Error("theme.file.reference", item,
                        "expected a path ending in .tokens.json");
      } else if (!context_->files->contains(*path)) {
        context_->Error("theme.file.missing", item,
                        absl::StrCat("the theme has no file ", *path));
      } else {
        files.push_back(*path);
        overlay_files_.push_back(*path);
      }
    }
    return files;
  }

  void ReadContexts(const base::JsonValue::Object& sources) {
    const base::JsonValue* contexts = Member(sources, "contexts");
    if (contexts == nullptr) {
      return;
    }
    const base::JsonValue::Object* axes = AsObject(contexts);
    if (axes == nullptr) {
      context_->Error("theme.manifest.type", "/tokens/contexts",
                      "contexts must be an object");
      return;
    }
    for (const base::JsonMember& axis : *axes) {
      const std::string member = Child("/tokens/contexts", axis.key);
      const auto known = context_->contract->token_contexts.find(axis.key);
      const base::JsonValue::Object* values = AsObject(&axis.value);
      if (known == context_->contract->token_contexts.end() ||
          values == nullptr) {
        context_->Error(
            "theme.token.context", member,
            absl::StrCat(axis.key, " is not a token context of the contract"));
        continue;
      }
      for (const base::JsonMember& entry : *values) {
        const std::string value_member = Child(member, entry.key);
        if (!known->second.contains(entry.key)) {
          context_->Error(
              "theme.token.context", value_member,
              absl::StrCat(entry.key, " is not a value of ", axis.key));
        }
        ReadList(&entry.value, value_member);
      }
    }
  }

  void ReadOptions() {
    const base::JsonValue::Object* options =
        AsObject(Member(*manifest_, "options"));
    if (options == nullptr) {
      return;
    }
    for (const base::JsonMember& option : *options) {
      const base::JsonValue::Object* body = AsObject(&option.value);
      const base::JsonValue::Object* tokens =
          body == nullptr ? nullptr : AsObject(Member(*body, "tokens"));
      if (tokens == nullptr) {
        continue;
      }
      const std::string member = Child(Child("/options", option.key), "tokens");
      for (const base::JsonMember& entry : *tokens) {
        ReadList(&entry.value, Child(member, entry.key));
      }
    }
  }

  void LoadInto(const std::string& path, TokenTable& table) {
    const TokenTable* loaded = Load(path);
    if (loaded == nullptr) {
      return;
    }
    for (const auto& [name, token] : *loaded) {
      table[name] = token;
    }
  }

  const TokenTable* Load(const std::string& path) {
    const auto cached = tables_.find(path);
    if (cached != tables_.end()) {
      return &cached->second;
    }
    const auto file = context_->files->find(path);
    if (file == context_->files->end()) {
      return nullptr;
    }
    absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
        file->second, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                       .max_entries = kMaxTokens});
    TokenTable table;
    if (parsed.ok()) {
      documents_.push_back(std::move(*parsed));
      if (const base::JsonValue::Object* root = AsObject(&documents_.back())) {
        Collect(*root, "", "", path, table);
      }
    } else {
      context_->ErrorIn(path, "theme.token.json", "",
                        std::string(parsed.status().message()));
    }
    return &tables_.emplace(path, std::move(table)).first->second;
  }

  [[nodiscard]] std::optional<std::string> EffectiveType(
      const std::string& path) const {
    std::string current = path;
    for (size_t step = 0; step <= kMaxAliasChain; ++step) {
      const auto found = base_table_.find(current);
      if (found == base_table_.end()) {
        return std::nullopt;
      }
      if (!found->second.type.empty()) {
        return found->second.type;
      }
      const std::optional<std::string> target =
          AliasTarget(found->second.value);
      if (!target.has_value()) {
        return std::nullopt;
      }
      current = *target;
    }
    return std::nullopt;
  }

  [[nodiscard]] const base::JsonValue* BaseLiteral(
      const std::string& name) const {
    std::string current = name;
    for (size_t step = 0; step <= kMaxAliasChain; ++step) {
      const auto found = base_table_.find(current);
      if (found == base_table_.end()) {
        return nullptr;
      }
      const std::optional<std::string> target =
          AliasTarget(found->second.value);
      if (!target.has_value()) {
        return found->second.value;
      }
      current = *target;
    }
    return nullptr;
  }

  void CheckBaseToken(const std::string& name, const std::string& type) {
    const auto found = base_table_.find(name);
    if (found == base_table_.end()) {
      context_->Error("theme.token.missing", "/tokens/base",
                      absl::StrCat("the semantic token ", name, " is missing"));
      return;
    }
    const std::string& file = found->second.file;
    const std::optional<std::string> target = AliasTarget(found->second.value);
    if (target.has_value() && !base_table_.contains(*target)) {
      context_->ErrorIn(file, "theme.token.alias", name,
                        absl::StrCat(name, " refers to ", *target,
                                     ", which no base file defines"));
      return;
    }
    if (target.has_value()) {
      const std::optional<std::string> aimed = EffectiveType(*target);
      if (aimed.has_value() && *aimed != type) {
        context_->ErrorIn(
            file, "theme.token.type", name,
            absl::StrCat(name, " must have the type ", type, " and refers to ",
                         *target, ", which has the type ", *aimed));
        return;
      }
    }
    const std::optional<std::string> actual = EffectiveType(name);
    if (!actual.has_value() || *actual != type) {
      context_->ErrorIn(
          file, "theme.token.type", name,
          absl::StrCat(name, " must have the type ", type,
                       actual.has_value() ? absl::StrCat(", not ", *actual)
                                          : std::string()));
    }
    if (actual.has_value() && *actual == type && type == "fontFamily") {
      if (const std::optional<std::string> problem =
              FontFamilyProblem(BaseLiteral(name), font_keys_)) {
        context_->ErrorIn(file, "theme.token.value", name,
                          absl::StrCat(name, ": ", *problem));
      }
    }
  }

  void CheckFileTokens(const std::string& path) {
    const Contract& contract = *context_->contract;
    const TokenTable* table = Load(path);
    if (table == nullptr) {
      return;
    }
    for (const auto& [name, token] : *table) {
      const auto semantic = contract.semantic_tokens.find(name);
      if (semantic == contract.semantic_tokens.end()) {
        continue;
      }
      if (!token.type.empty() && token.type != semantic->second) {
        context_->ErrorIn(path, "theme.token.type", name,
                          absl::StrCat(name, " must have the type ",
                                       semantic->second, ", not ", token.type));
        continue;
      }
      if (const std::optional<std::string> problem =
              ValueProblem(name, semantic->second, token.value,
                           contract.max_transition_ms, font_keys_)) {
        context_->ErrorIn(path, "theme.token.value", name,
                          absl::StrCat(name, ": ", *problem));
      }
    }
  }

  void CheckSemantic() {
    for (const auto& [name, type] : context_->contract->semantic_tokens) {
      CheckBaseToken(name, type);
    }
    std::set<std::string> checked;
    for (const std::string& path : overlay_files_) {
      if (checked.insert(path).second) {
        CheckFileTokens(path);
      }
    }
  }

  ManifestContext* context_;
  const base::JsonValue::Object* manifest_;
  TokenTable base_table_;
  std::map<std::string, TokenTable> tables_;
  std::vector<std::string> overlay_files_;
  std::set<std::string> font_keys_;
  std::deque<base::JsonValue> documents_;
};

}

void CheckTokenSources(ManifestContext& context,
                       const base::JsonValue::Object& manifest) {
  TokenChecker(context, manifest).Run();
}

std::optional<std::string> TokenValueProblem(std::string_view path,
                                             std::string_view type,
                                             const base::JsonValue* value,
                                             int64_t max_duration_ms) {
  return ValueProblem(path, type, value, max_duration_ms, {});
}

}
