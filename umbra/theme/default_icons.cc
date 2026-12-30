#include "umbra/theme/default_icons.h"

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
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

bool PlainPathData(std::string_view data) {
  return !data.empty() &&
         data.find_first_of("'\"<>&") == std::string_view::npos;
}

std::string PathSvg(std::string_view path) {
  return absl::StrCat("<svg viewBox='0 0 24 24'><path d='", path, "'/></svg>");
}

absl::StatusOr<DefaultIcon> ReadDefaultIcon(const base::JsonValue& entry) {
  const base::JsonValue::Object* object = AsObject(&entry);
  const std::string* name =
      object == nullptr ? nullptr : AsString(Member(*object, "name"));
  const std::string* path =
      object == nullptr ? nullptr : AsString(Member(*object, "path"));
  const std::string* drawing =
      object == nullptr ? nullptr : AsString(Member(*object, "svg"));
  const std::string* legacy =
      object == nullptr ? nullptr : AsString(Member(*object, "legacyPath"));
  if (name == nullptr || name->empty() ||
      (path == nullptr && drawing == nullptr) ||
      (path != nullptr && (drawing != nullptr || !PlainPathData(*path))) ||
      (legacy != nullptr && (drawing == nullptr || !PlainPathData(*legacy)))) {
    return absl::InvalidArgumentError(
        "an icon in the catalogue needs a name and one drawing");
  }
  std::string svg =
      drawing == nullptr
          ? PathSvg(*path)
          : absl::StrCat("<svg viewBox='0 0 24 24'>", *drawing, "</svg>");
  if (const absl::StatusOr<SvgIcon> icon = ReadSvgIcon(svg); !icon.ok()) {
    return absl::InvalidArgumentError(absl::StrCat(
        "the icon ", *name, " is not valid: ", icon.status().message()));
  }
  std::string legacy_svg = legacy == nullptr ? std::string() : PathSvg(*legacy);
  if (!legacy_svg.empty()) {
    if (const auto icon = ReadSvgIcon(legacy_svg); !icon.ok()) {
      return absl::InvalidArgumentError(
          absl::StrCat("the legacy icon ", *name,
                       " is not valid: ", icon.status().message()));
    }
  }
  return DefaultIcon{.name = *name,
                     .svg = std::move(svg),
                     .legacy_svg = std::move(legacy_svg)};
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
    absl::StatusOr<DefaultIcon> icon = ReadDefaultIcon(entry);
    if (!icon.ok()) {
      return icon.status();
    }
    if (!names.insert(icon->name).second) {
      return absl::InvalidArgumentError(
          absl::StrCat("the icon catalogue repeats ", icon->name));
    }
    icons.push_back(*std::move(icon));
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

}
