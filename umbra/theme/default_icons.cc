#include "umbra/theme/default_icons.h"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

bool PlainPathData(std::string_view data) {
  return !data.empty() &&
         data.find_first_of("'\"<>&") == std::string_view::npos;
}

}

absl::StatusOr<std::vector<DefaultIcon>> ParseDefaultIcons(
    std::string_view json) {
  absl::StatusOr<base::JsonValue> parsed =
      base::ParseJson(json, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                             .max_entries = kMaxTokens});
  if (!parsed.ok()) {
    return parsed.status();
  }
  const base::JsonValue::Object* top = AsObject(&*parsed);
  const base::JsonValue::Array* entries =
      top == nullptr ? nullptr : AsArray(Member(*top, "icons"));
  if (entries == nullptr || entries->empty()) {
    return absl::InvalidArgumentError("the icon catalogue has no icons");
  }
  std::vector<DefaultIcon> icons;
  std::set<std::string> names;
  for (const base::JsonValue& entry : *entries) {
    const base::JsonValue::Object* object = AsObject(&entry);
    const std::string* name =
        object == nullptr ? nullptr : AsString(Member(*object, "name"));
    const std::string* path =
        object == nullptr ? nullptr : AsString(Member(*object, "path"));
    if (name == nullptr || name->empty() || path == nullptr ||
        !PlainPathData(*path)) {
      return absl::InvalidArgumentError(
          "an icon in the catalogue needs a name and plain path data");
    }
    if (!names.insert(*name).second) {
      return absl::InvalidArgumentError(
          absl::StrCat("the icon catalogue repeats ", *name));
    }
    std::string svg =
        absl::StrCat("<svg viewBox='0 0 24 24'><path d='", *path, "'/></svg>");
    if (const absl::StatusOr<SvgIcon> icon = ReadSvgIcon(svg); !icon.ok()) {
      return absl::InvalidArgumentError(absl::StrCat(
          "the icon ", *name, " is not valid: ", icon.status().message()));
    }
    icons.push_back(DefaultIcon{.name = *name, .svg = std::move(svg)});
  }
  return icons;
}

const std::vector<DefaultIcon>& EmbeddedIcons() {
  static const std::vector<DefaultIcon> kIcons = [] {
    absl::StatusOr<std::vector<DefaultIcon>> icons =
        ParseDefaultIcons(EmbeddedIconsJson());
    return icons.ok() ? std::move(*icons) : std::vector<DefaultIcon>();
  }();
  return kIcons;
}

const DefaultIcon* FindDefaultIcon(std::string_view name) {
  for (const DefaultIcon& icon : EmbeddedIcons()) {
    if (icon.name == name) {
      return &icon;
    }
  }
  return nullptr;
}

absl::StatusOr<std::map<std::string, ResolvedIcon>> ResolveIcons(
    const ThemeFiles& files, const Contract& contract) {
  const auto manifest_file = files.find(std::string(kManifestFile));
  if (manifest_file == files.end()) {
    return absl::InvalidArgumentError("the theme has no theme.json");
  }
  absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      manifest_file->second, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                              .max_entries = kMaxTokens});
  if (!parsed.ok()) {
    return parsed.status();
  }
  const base::JsonValue::Object* manifest = AsObject(&*parsed);
  if (manifest == nullptr) {
    return absl::InvalidArgumentError("theme.json must be an object");
  }
  const base::JsonValue::Object* declared =
      AsObject(Member(*manifest, "icons"));
  std::map<std::string, ResolvedIcon> resolved;
  for (const std::string& name : contract.replaceable_icons) {
    const DefaultIcon* fallback = FindDefaultIcon(name);
    if (fallback == nullptr) {
      return absl::FailedPreconditionError(
          absl::StrCat("the embedded icons have no ", name));
    }
    ResolvedIcon icon{.name = name,
                      .svg = fallback->svg,
                      .file = absl::StrCat("icons/", name, ".svg"),
                      .from_theme = false};
    const std::string* path =
        declared == nullptr ? nullptr : AsString(Member(*declared, name));
    if (path != nullptr) {
      const auto file = files.find(*path);
      if (file == files.end()) {
        return absl::InvalidArgumentError(
            absl::StrCat("the theme has no file ", *path));
      }
      icon.svg = file->second;
      icon.file = *path;
      icon.from_theme = true;
    }
    resolved.emplace(name, std::move(icon));
  }
  return resolved;
}

}
