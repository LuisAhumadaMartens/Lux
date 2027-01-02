#include <cstdint>
#include <map>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/default_icons.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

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
  const auto* requirements = AsObject(Member(*manifest, "requires"));
  const int64_t required =
      requirements == nullptr
          ? 1
          : AsInteger(Member(*requirements, "contract")).value_or(1);
  std::map<std::string, ResolvedIcon> resolved;
  for (const std::string& name : contract.replaceable_icons) {
    const DefaultIcon* fallback = FindDefaultIcon(name);
    if (fallback == nullptr) {
      return absl::FailedPreconditionError(
          absl::StrCat("the embedded icons have no ", name));
    }
    const auto introduction = contract.icon_introduction.find(name);
    const bool legacy = !fallback->legacy_svg.empty() &&
                        introduction != contract.icon_introduction.end() &&
                        required < introduction->second;
    ResolvedIcon icon{.name = name,
                      .svg = legacy ? fallback->legacy_svg : fallback->svg,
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
