#include "umbra/theme/resolver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "penumbra/interface/port_types.h"
#include "resolver_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/default_icons.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr std::array<std::string_view, 5> kAxes = {
    "scheme", "contrast", "density", "motion", "dynamic-range"};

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
  if (const base::JsonValue::Object* root = AsObject(Member(group, "$root"))) {
    if (const base::JsonValue* value = Member(*root, "$value")) {
      std::string token_type = type;
      if (const std::string* declared = AsString(Member(*root, "$type"))) {
        token_type = *declared;
      }
      table[prefix] =
          Token{.type = std::move(token_type), .value = value, .file = file};
    }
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

std::vector<std::string> StringList(const base::JsonValue* value) {
  std::vector<std::string> result;
  if (const base::JsonValue::Array* array = AsArray(value)) {
    for (const base::JsonValue& item : *array) {
      if (const std::string* text = AsString(&item)) {
        result.push_back(*text);
      }
    }
  }
  return result;
}

class Loader {
 public:
  Loader(ThemeData& data, std::vector<Diagnostic>& diagnostics)
      : data_(&data), diagnostics_(&diagnostics) {}

  bool Load(const base::JsonValue::Object& manifest) {
    data_->id = AsString(Member(manifest, "id")) != nullptr
                    ? *AsString(Member(manifest, "id"))
                    : std::string();
    data_->schemes = StringList(Member(manifest, "schemes"));
    if (data_->schemes.empty()) {
      data_->schemes.assign(data_->contract.schemes.begin(),
                            data_->contract.schemes.end());
    }
    const base::JsonValue::Object* tokens =
        AsObject(Member(manifest, "tokens"));
    if (tokens == nullptr) {
      return Fail("theme.manifest.required", "the manifest has no tokens");
    }
    data_->base_files = StringList(Member(*tokens, "base"));
    ReadContexts(*tokens);
    ReadOptions(manifest);
    ReadSettings(manifest);
    ReadFilters(manifest);
    for (const std::string& path : AllFiles()) {
      LoadFile(path);
    }
    return ok_;
  }

 private:
  bool Fail(std::string rule, std::string message) {
    ok_ = false;
    Report(*diagnostics_, Severity::kError, std::move(rule), "", "",
           std::move(message));
    return false;
  }

  void ReadContexts(const base::JsonValue::Object& tokens) {
    const base::JsonValue::Object* axes = AsObject(Member(tokens, "contexts"));
    if (axes == nullptr) {
      return;
    }
    for (const base::JsonMember& axis : *axes) {
      const base::JsonValue::Object* values = AsObject(&axis.value);
      if (values == nullptr) {
        continue;
      }
      for (const base::JsonMember& entry : *values) {
        data_->context_files[axis.key][entry.key] = StringList(&entry.value);
      }
    }
  }

  void ReadFilters(const base::JsonValue::Object& manifest) {
    const base::JsonValue::Object* filters =
        AsObject(Member(manifest, "filters"));
    if (filters == nullptr) {
      return;
    }
    for (const base::JsonMember& stack : *filters) {
      data_->filters[stack.key] = stack.value;
    }
  }

  void ReadSettings(const base::JsonValue::Object& manifest) {
    for (const auto& [member, key] : data_->contract.member_settings) {
      if (const base::JsonValue* value = Member(manifest, member)) {
        data_->settings[key] = *value;
      }
    }
    if (const base::JsonValue::Object* settings =
            AsObject(Member(manifest, "settings"))) {
      for (const base::JsonMember& setting : *settings) {
        data_->settings[setting.key] = setting.value;
      }
    }
  }

  void ReadOptions(const base::JsonValue::Object& manifest) {
    const base::JsonValue::Object* options =
        AsObject(Member(manifest, "options"));
    if (options == nullptr) {
      return;
    }
    for (const base::JsonMember& option : *options) {
      const base::JsonValue::Object* body = AsObject(&option.value);
      if (body == nullptr) {
        continue;
      }
      OptionData& data = data_->options[option.key];
      for (const std::string& value : StringList(Member(*body, "values"))) {
        data.values.insert(value);
      }
      if (const std::string* initial = AsString(Member(*body, "default"))) {
        data.default_value = *initial;
      }
      if (const base::JsonValue::Object* files =
              AsObject(Member(*body, "tokens"))) {
        for (const base::JsonMember& entry : *files) {
          data.files[entry.key] = StringList(&entry.value);
        }
      }
      if (const base::JsonValue::Object* overlays =
              AsObject(Member(*body, "settings"))) {
        for (const base::JsonMember& overlay : *overlays) {
          const base::JsonValue::Object* values = AsObject(&overlay.value);
          if (values == nullptr) {
            continue;
          }
          for (const base::JsonMember& setting : *values) {
            data.settings[overlay.key][setting.key] = setting.value;
          }
        }
      }
    }
  }

  [[nodiscard]] std::set<std::string> AllFiles() const {
    std::set<std::string> paths(data_->base_files.begin(),
                                data_->base_files.end());
    for (const auto& [axis, values] : data_->context_files) {
      for (const auto& [value, files] : values) {
        paths.insert(files.begin(), files.end());
      }
    }
    for (const auto& [name, option] : data_->options) {
      for (const auto& [value, files] : option.files) {
        paths.insert(files.begin(), files.end());
      }
    }
    return paths;
  }

  void LoadFile(const std::string& path) {
    const auto content = data_->files.find(path);
    if (content == data_->files.end()) {
      Fail("theme.file.missing", absl::StrCat("the theme has no file ", path));
      return;
    }
    absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
        content->second, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                          .max_entries = kMaxTokens});
    if (!parsed.ok()) {
      Fail("theme.token.json",
           absl::StrCat(path, ": ", parsed.status().message()));
      return;
    }
    TokenFile& file = data_->token_files[path];
    file.document = std::move(*parsed);
    if (const base::JsonValue::Object* root = AsObject(&file.document)) {
      Collect(*root, "", "", path, file.table);
    }
  }

  ThemeData* data_;
  std::vector<Diagnostic>* diagnostics_;
  bool ok_ = true;
};

std::string DescribeContexts(const Contexts& contexts) {
  return absl::StrCat("scheme=", contexts.scheme,
                      " contrast=", contexts.high_contrast ? "high" : "normal",
                      " density=", contexts.density, " motion=",
                      contexts.reduced_motion ? "reduced" : "normal",
                      " dynamic-range=", contexts.hdr ? "hdr" : "sdr");
}

std::string DescribeOptions(const std::map<std::string, std::string>& options) {
  std::vector<std::string> entries;
  entries.reserve(options.size());
  for (const auto& [name, value] : options) {
    entries.push_back(absl::StrCat(name, "=", value));
  }
  return absl::StrCat("options [", absl::StrJoin(entries, ", "), "]");
}

class Resolution {
 public:
  Resolution(const ThemeData& data, const Selection& selection,
             std::vector<Diagnostic>& diagnostics)
      : data_(&data),
        contract_(&data.contract),
        selection_(&selection),
        diagnostics_(&diagnostics) {}

  std::shared_ptr<const ResolvedTheme> Run() {
    ReadOptions();
    CheckContexts();
    if (!ok_) {
      return nullptr;
    }
    MergeSources();
    ApplyOverrides();
    if (!ok_) {
      return nullptr;
    }
    std::map<std::string, Candidate> candidates;
    for (const auto& [name, type] : contract_->semantic_tokens) {
      if (!table_.contains(name)) {
        Error("theme.token.missing", name,
              absl::StrCat("the semantic token ", name, " is missing"));
        continue;
      }
      Build(name, type, candidates);
    }
    for (const auto& [name, type] : contract_->component_tokens) {
      if (table_.contains(name)) {
        Build(name, type, candidates);
      }
    }
    BuildFilters();
    if (!ok_) {
      return nullptr;
    }
    const std::string description =
        absl::StrCat(DescribeOptions(options_), ", ",
                     DescribeContexts(selection_->contexts));
    if (!CheckContrast(*contract_, candidates, description, *diagnostics_)) {
      return nullptr;
    }
    return Publish(std::move(candidates));
  }

 private:
  void Error(std::string rule, std::string member, std::string message) {
    ok_ = false;
    Report(*diagnostics_, Severity::kError, std::move(rule), "",
           std::move(member), std::move(message));
  }

  void ReadOptions() {
    std::map<std::string, std::string> given;
    std::set<std::string> repeated;
    for (const std::string& entry : selection_->options) {
      const size_t split = entry.find('=');
      if (split == std::string::npos || split == 0) {
        Error(
            "theme.option.entry", entry,
            absl::StrCat("the option entry \"", entry, "\" is not name=value"));
        continue;
      }
      const std::string name = entry.substr(0, split);
      if (!given.emplace(name, entry.substr(split + 1)).second) {
        repeated.insert(name);
      }
    }
    for (const auto& [name, option] : data_->options) {
      if (repeated.contains(name)) {
        Error("theme.option.duplicate", name,
              absl::StrCat("the option ", name, " is given more than once"));
        continue;
      }
      const auto value = given.find(name);
      if (value == given.end()) {
        options_[name] = option.default_value;
      } else if (option.values.contains(value->second)) {
        options_[name] = value->second;
      } else {
        Error("theme.option.value", name,
              absl::StrCat("\"", value->second,
                           "\" is not a value of the option ", name));
      }
    }
  }

  void CheckContexts() {
    const Contexts& contexts = selection_->contexts;
    if (std::ranges::find(data_->schemes, contexts.scheme) ==
        data_->schemes.end()) {
      Error("theme.context.scheme", "scheme",
            absl::StrCat("the theme does not offer the scheme ",
                         contexts.scheme));
    }
    const auto density = contract_->token_contexts.find("density");
    if (density == contract_->token_contexts.end() ||
        !density->second.contains(contexts.density)) {
      Error(
          "theme.context.density", "density",
          absl::StrCat(contexts.density, " is not a density of the contract"));
    }
  }

  void Overlay(const std::vector<std::string>& files) {
    for (const std::string& path : files) {
      const auto file = data_->token_files.find(path);
      if (file == data_->token_files.end()) {
        continue;
      }
      for (const auto& [name, token] : file->second.table) {
        table_[name] = token;
      }
    }
  }

  void OverlayContext(std::string_view axis, std::string_view value) {
    const auto values = data_->context_files.find(std::string(axis));
    if (values == data_->context_files.end()) {
      return;
    }
    const auto files = values->second.find(std::string(value));
    if (files != values->second.end()) {
      Overlay(files->second);
    }
  }

  void MergeSources() {
    for (const auto& [name, alias] : contract_->component_defaults) {
      const auto type = contract_->component_tokens.find(name);
      if (type == contract_->component_tokens.end()) {
        continue;
      }
      defaults_.push_back(
          base::JsonValue{.value = absl::StrCat("{", alias, "}")});
      table_[name] =
          Token{.type = type->second, .value = &defaults_.back(), .file = ""};
    }
    Overlay(data_->base_files);
    for (const auto& [name, option] : data_->options) {
      const auto selected = options_.find(name);
      if (selected == options_.end()) {
        continue;
      }
      const auto files = option.files.find(selected->second);
      if (files != option.files.end()) {
        Overlay(files->second);
      }
    }
    const Contexts& contexts = selection_->contexts;
    OverlayContext(kAxes[0], contexts.scheme);
    if (contexts.high_contrast) {
      OverlayContext(kAxes[1], "high");
    }
    OverlayContext(kAxes[2], contexts.density);
    if (contexts.reduced_motion) {
      OverlayContext(kAxes[3], "reduced");
    }
    if (contexts.hdr) {
      OverlayContext(kAxes[4], "hdr");
    }
  }

  [[nodiscard]] std::optional<std::string> ContractType(
      const std::string& name) const {
    if (const auto semantic = contract_->semantic_tokens.find(name);
        semantic != contract_->semantic_tokens.end()) {
      return semantic->second;
    }
    if (const auto component = contract_->component_tokens.find(name);
        component != contract_->component_tokens.end()) {
      return component->second;
    }
    return std::nullopt;
  }

  void ApplyOverrides() {
    for (const auto& [name, text] : selection_->token_overrides) {
      const std::optional<std::string> type = ContractType(name);
      if (!type.has_value()) {
        Error("theme.override.unknown", name,
              absl::StrCat(name, " is not a token of the contract"));
        continue;
      }
      absl::StatusOr<base::JsonValue> parsed =
          base::ParseJson(text, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                                 .max_entries = kMaxTokens});
      if (!parsed.ok()) {
        Error("theme.override.json", name,
              absl::StrCat(name, ": ", parsed.status().message()));
        continue;
      }
      overrides_.push_back(std::move(*parsed));
      if (const std::optional<std::string> problem = TokenValueProblem(
              name, *type, &overrides_.back(), contract_->max_transition_ms)) {
        Error("theme.override.value", name, absl::StrCat(name, ": ", *problem));
        continue;
      }
      table_[name] = Token{
          .type = *type, .value = &overrides_.back(), .file = "overrides"};
    }
  }

  const Token* Follow(const std::string& name, size_t& hops) {
    std::set<std::string> seen;
    std::string current = name;
    while (true) {
      const auto found = table_.find(current);
      if (found == table_.end()) {
        Error("theme.token.alias", name,
              absl::StrCat(name, " refers to ", current,
                           ", which the selection does not define"));
        return nullptr;
      }
      const std::optional<std::string> target =
          AliasTarget(found->second.value);
      if (!target.has_value()) {
        return &found->second;
      }
      if (!seen.insert(current).second) {
        Error("theme.alias.cycle", name,
              absl::StrCat("the alias chain of ", name, " is a cycle"));
        return nullptr;
      }
      if (++hops > kMaxAliasChain) {
        Error("theme.alias.chain", name,
              absl::StrCat("the alias chain of ", name, " is longer than ",
                           kMaxAliasChain));
        return nullptr;
      }
      current = *target;
    }
  }

  bool Substitute(const base::JsonValue& input, size_t hops,
                  base::JsonValue& output) {
    if (const std::optional<std::string> target = AliasTarget(&input)) {
      const Token* token = Follow(*target, hops);
      return token != nullptr && Substitute(*token->value, hops, output);
    }
    if (const base::JsonValue::Array* array = AsArray(&input)) {
      base::JsonValue::Array items;
      for (const base::JsonValue& item : *array) {
        base::JsonValue copy;
        if (!Substitute(item, hops, copy)) {
          return false;
        }
        items.push_back(std::move(copy));
      }
      output.value = std::move(items);
      return true;
    }
    if (const base::JsonValue::Object* object = AsObject(&input)) {
      base::JsonValue::Object members;
      for (const base::JsonMember& member : *object) {
        base::JsonValue copy;
        if (!Substitute(member.value, hops, copy)) {
          return false;
        }
        members.push_back(
            base::JsonMember{.key = member.key, .value = std::move(copy)});
      }
      output.value = std::move(members);
      return true;
    }
    output = input;
    return true;
  }

  std::optional<PaletteColours> MapAll(const base::JsonValue& value,
                                       const std::string& name) {
    const absl::StatusOr<Colour> colour = ReadColour(value);
    if (!colour.ok()) {
      Error("theme.colour.invalid", name,
            absl::StrCat(name, ": ", colour.status().message()));
      return std::nullopt;
    }
    PaletteColours mapped;
    for (const Palette palette : kPalettes) {
      mapped.at(static_cast<size_t>(palette)) = MapColour(*colour, palette);
    }
    return mapped;
  }

  void BuildShadowColours(const base::JsonValue& value, const std::string& name,
                          Candidate& candidate) {
    std::vector<const base::JsonValue*> layers;
    if (const base::JsonValue::Array* array = AsArray(&value)) {
      for (const base::JsonValue& layer : *array) {
        layers.push_back(&layer);
      }
    } else {
      layers.push_back(&value);
    }
    for (const base::JsonValue* layer : layers) {
      const base::JsonValue::Object* object = AsObject(layer);
      const base::JsonValue* colour =
          object == nullptr ? nullptr : Member(*object, "color");
      if (colour == nullptr) {
        Error("theme.token.value", name,
              absl::StrCat(name, ": a shadow layer has no colour"));
        return;
      }
      if (const std::optional<PaletteColours> mapped = MapAll(*colour, name)) {
        candidate.colours.push_back(*mapped);
      }
    }
  }

  void Build(const std::string& name, const std::string& type,
             std::map<std::string, Candidate>& candidates) {
    const auto found = table_.find(name);
    if (!found->second.type.empty() && found->second.type != type) {
      Error("theme.token.type", name,
            absl::StrCat(name, " must have the type ", type, ", not ",
                         found->second.type));
      return;
    }
    Candidate candidate;
    candidate.type = type;
    if (!Substitute(*found->second.value, 0, candidate.value)) {
      return;
    }
    if (type == "color") {
      if (const std::optional<PaletteColours> mapped =
              MapAll(candidate.value, name)) {
        candidate.colours.push_back(*mapped);
      }
    } else if (type == "shadow") {
      BuildShadowColours(candidate.value, name, candidate);
    }
    candidates[name] = std::move(candidate);
  }

  void BuildFilters() {
    for (const auto& [name, value] : data_->filters) {
      const base::JsonValue::Array* operations = FilterOperations(value);
      if (operations == nullptr) {
        continue;
      }
      ResolvedFilterStack stack;
      for (const base::JsonValue& operation : *operations) {
        AddFilterOperation(name, operation, stack);
      }
      filters_[name] = stack;
    }
  }

  static const base::JsonValue::Array* FilterOperations(
      const base::JsonValue& value) {
    const base::JsonValue::Array* operations = AsArray(&value);
    if (operations == nullptr || operations->size() != 1) {
      return operations;
    }
    const base::JsonValue::Object* only = AsObject(&operations->front());
    const base::JsonValue* fallback =
        only == nullptr ? nullptr : Member(*only, "fallback");
    return fallback == nullptr ? operations : AsArray(fallback);
  }

  void AddFilterOperation(const std::string& name, const base::JsonValue& value,
                          ResolvedFilterStack& stack) {
    const base::JsonValue::Object* operation = AsObject(&value);
    const std::string* op =
        operation == nullptr ? nullptr : AsString(Member(*operation, "op"));
    if (op == nullptr) {
      return;
    }
    if (*op == "blur") {
      if (const std::optional<double> radius =
              AsNumber(Member(*operation, "radius_px"))) {
        stack.blur_radius_px = radius;
      }
      stack.filter.blur_percent = static_cast<float>(
          AsNumber(Member(*operation, "radius_percent")).value_or(0.0));
      return;
    }
    const std::optional<penumbra::VideoFilterKind> kind = FilterKind(*op);
    penumbra::VideoFilterStack& filter = stack.filter;
    if (!kind.has_value() ||
        filter.operation_count >= penumbra::kMaxVideoFilterOperations) {
      return;
    }
    penumbra::VideoFilterOperation& target =
        filter.operations.at(filter.operation_count);
    target.kind = *kind;
    target.amount = static_cast<float>(
        AsNumber(Member(*operation, "amount")).value_or(1.0));
    if (*kind == penumbra::VideoFilterKind::kTint) {
      const base::JsonValue* colour = Member(*operation, "color");
      base::JsonValue resolved;
      if (colour == nullptr || !Substitute(*colour, 0, resolved)) {
        return;
      }
      const std::optional<PaletteColours> mapped = MapAll(resolved, name);
      if (!mapped.has_value()) {
        return;
      }
      target.colour =
          ToVideoColour(mapped->at(static_cast<size_t>(selection_->palette)),
                        selection_->palette);
    }
    ++filter.operation_count;
  }

  static std::optional<penumbra::VideoFilterKind> FilterKind(
      std::string_view name) {
    using Kind = penumbra::VideoFilterKind;
    constexpr std::array<std::pair<std::string_view, Kind>, 7> kKinds = {
        {{"brightness", Kind::kBrightness},
         {"contrast", Kind::kContrast},
         {"saturate", Kind::kSaturate},
         {"tint", Kind::kTint},
         {"opacity", Kind::kOpacity},
         {"vignette", Kind::kVignette},
         {"noise", Kind::kNoise}}};
    for (const auto& [text, kind] : kKinds) {
      if (text == name) {
        return kind;
      }
    }
    return std::nullopt;
  }

  std::shared_ptr<const ResolvedTheme> Publish(
      std::map<std::string, Candidate> candidates) {
    auto theme = std::make_shared<ResolvedTheme>();
    theme->id = data_->id;
    theme->palette = selection_->palette;
    theme->contexts = selection_->contexts;
    theme->options = options_;
    theme->icons = data_->icons;
    theme->settings = data_->settings;
    theme->filters = std::move(filters_);
    for (const auto& [name, value] : options_) {
      const auto option = data_->options.find(name);
      if (option == data_->options.end()) {
        continue;
      }
      const auto overlay = option->second.settings.find(value);
      if (overlay == option->second.settings.end()) {
        continue;
      }
      for (const auto& [key, setting] : overlay->second) {
        theme->settings[key] = setting;
      }
    }
    const auto index = static_cast<size_t>(selection_->palette);
    for (auto& [name, candidate] : candidates) {
      ResolvedToken token;
      token.type = std::move(candidate.type);
      token.value = std::move(candidate.value);
      for (const PaletteColours& colours : candidate.colours) {
        token.colours.push_back(colours.at(index));
      }
      theme->tokens[name] = std::move(token);
    }
    return theme;
  }

  const ThemeData* data_;
  const Contract* contract_;
  const Selection* selection_;
  std::vector<Diagnostic>* diagnostics_;
  bool ok_ = true;
  std::map<std::string, std::string> options_;
  TokenTable table_;
  std::deque<base::JsonValue> defaults_;
  std::deque<base::JsonValue> overrides_;
  std::map<std::string, ResolvedFilterStack> filters_;
};

bool LoadIcons(ThemeData& data, std::vector<Diagnostic>& diagnostics) {
  const absl::StatusOr<std::map<std::string, ResolvedIcon>> resolved =
      ResolveIcons(data.files, data.contract);
  if (!resolved.ok()) {
    Report(diagnostics, Severity::kError, "theme.icon.resolve", "theme.json",
           "/icons", std::string(resolved.status().message()));
    return false;
  }
  auto icons = std::make_shared<std::map<std::string, SvgIcon>>();
  for (const auto& [name, icon] : *resolved) {
    absl::StatusOr<SvgIcon> parsed = ReadSvgIcon(icon.svg);
    if (!parsed.ok()) {
      Report(diagnostics, Severity::kError, "theme.icon.invalid",
             absl::StrCat("icons/", name, ".svg"), "",
             absl::StrCat(name, ": ", parsed.status().message()));
      return false;
    }
    icons->emplace(name, *std::move(parsed));
  }
  data.icons = std::move(icons);
  return true;
}

std::vector<Contexts> EveryContext(const ThemeData& data) {
  std::vector<Contexts> all;
  std::vector<std::string> densities;
  if (const auto found = data.contract.token_contexts.find("density");
      found != data.contract.token_contexts.end()) {
    densities.assign(found->second.begin(), found->second.end());
  }
  for (const std::string& scheme : data.schemes) {
    for (const bool high_contrast : {false, true}) {
      for (const std::string& density : densities) {
        for (const bool reduced_motion : {false, true}) {
          for (const bool hdr : {false, true}) {
            all.push_back(Contexts{.scheme = scheme,
                                   .high_contrast = high_contrast,
                                   .density = density,
                                   .reduced_motion = reduced_motion,
                                   .hdr = hdr});
          }
        }
      }
    }
  }
  return all;
}

}

std::unique_ptr<ThemeResolver> ThemeResolver::Create(
    ThemeFiles files, const Contract& contract,
    std::vector<Diagnostic>& diagnostics) {
  if (!ValidateTheme(files, contract, diagnostics)) {
    return nullptr;
  }
  auto data = std::make_shared<ThemeData>();
  data->contract = contract;
  data->files = std::move(files);
  absl::StatusOr<base::JsonValue> manifest =
      base::ParseJson(data->files.at(std::string(kManifestFile)),
                      base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                       .max_entries = kMaxTokens});
  const base::JsonValue::Object* root =
      manifest.ok() ? AsObject(&*manifest) : nullptr;
  if (root == nullptr || !Loader(*data, diagnostics).Load(*root)) {
    return nullptr;
  }
  if (!LoadIcons(*data, diagnostics)) {
    return nullptr;
  }
  bool accepted = true;
  for (const Contexts& contexts : EveryContext(*data)) {
    const Selection selection{.contexts = contexts,
                              .options = {},
                              .token_overrides = {},
                              .palette = Palette::kSrgb};
    accepted =
        Resolution(*data, selection, diagnostics).Run() != nullptr && accepted;
  }
  if (!accepted) {
    return nullptr;
  }
  return std::unique_ptr<ThemeResolver>(new ThemeResolver(std::move(data)));
}

penumbra::VideoColour ToVideoColour(const Rgba& colour, Palette palette) {
  constexpr double kMaxChannel = 255.0;
  const auto channel = [](double value) {
    return static_cast<uint8_t>(
        std::lround(std::clamp(value, 0.0, 1.0) * kMaxChannel));
  };
  const Rgba rgba = ToExtendedSrgb(colour, palette);
  return penumbra::VideoColour{.red = channel(rgba.red),
                               .green = channel(rgba.green),
                               .blue = channel(rgba.blue),
                               .alpha = channel(rgba.alpha)};
}

std::shared_ptr<const ResolvedTheme> ThemeResolver::Resolve(
    const Selection& selection, std::vector<Diagnostic>& diagnostics) const {
  return Resolution(*data_, selection, diagnostics).Run();
}

bool ThemeResolver::Select(const Selection& selection,
                           std::vector<Diagnostic>& diagnostics) {
  std::shared_ptr<const ResolvedTheme> resolved =
      Resolve(selection, diagnostics);
  if (resolved == nullptr) {
    return false;
  }
  current_ = std::move(resolved);
  return true;
}

}
