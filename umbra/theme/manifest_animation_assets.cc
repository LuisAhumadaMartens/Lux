#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "animation_spec.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/default_icons.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {
namespace {

constexpr std::string_view kFrom = "from";
constexpr std::string_view kTo = "to";

struct Subpath {
  size_t segments = 0;
  bool closed = false;

  friend bool operator==(const Subpath&, const Subpath&) = default;
};

using PartShape = std::vector<Subpath>;
using Shapes = std::map<std::string, PartShape>;

using SourceList = std::vector<std::pair<std::string, const Shapes*>>;

struct RestEnds {
  bool start = false;
  bool end = false;
};

size_t SegmentCount(const PartShape& part) {
  size_t total = 0;
  for (const Subpath& subpath : part) {
    total += subpath.segments;
  }
  return total;
}

Shapes ShapesOf(const SvgIcon& icon) {
  Shapes shapes;
  size_t ordinal = 0;
  for (const SvgNode& node : icon.nodes) {
    if (node.commands.empty()) {
      continue;
    }
    const auto id = node.attributes.find("id");
    const std::string key =
        id == node.attributes.end() ? absl::StrCat("#", ordinal) : id->second;
    ++ordinal;
    PartShape part;
    for (const SvgCommand& command : node.commands) {
      switch (command.op) {
        case SvgOp::kMove:
          part.push_back(Subpath{});
          break;
        case SvgOp::kLine:
        case SvgOp::kCubic:
          if (!part.empty()) {
            ++part.back().segments;
          }
          break;
        case SvgOp::kClose:
          if (!part.empty()) {
            part.back().closed = true;
          }
          break;
      }
    }
    shapes[key] = std::move(part);
  }
  return shapes;
}

std::string TargetKind(std::string_view target) {
  const size_t dot = target.find('.');
  const std::string_view head = target.substr(0, dot);
  if (dot == std::string_view::npos) {
    return std::string(head);
  }
  if (target.find('.', dot + 1) != std::string_view::npos) {
    return {};
  }
  if (head == "menu") {
    return std::string(target);
  }
  if (head == "icon") {
    return "icon.part";
  }
  if (head == "decoration" || head == "region") {
    return std::string(head);
  }
  return {};
}

bool IsVectorProperty(AnimationProperty property) {
  return property != AnimationProperty::kOpacity &&
         property != AnimationProperty::kTranslate &&
         property != AnimationProperty::kScale &&
         property != AnimationProperty::kRotate;
}

RestEnds RestFor(const std::string& slot, const AnimationSlot& info,
                 std::string_view target) {
  if (info.is_loop || slot == "controls.hide" || info.direction == "mirrored") {
    return {.start = false, .end = false};
  }
  if (slot == "menu.close") {
    return {.start = true, .end = false};
  }
  if (info.direction == "reversible") {
    return {.start = target != "preview", .end = true};
  }
  return {.start = false, .end = true};
}

bool IsRestingValue(const KeyframeSpec& keyframe, AnimationProperty property) {
  switch (property) {
    case AnimationProperty::kOpacity:
      return keyframe.numbers[0] == 1;
    case AnimationProperty::kTranslate:
      return keyframe.numbers[0] == 0 && keyframe.numbers[1] == 0;
    case AnimationProperty::kScale:
      return keyframe.numbers[0] == 1 && keyframe.numbers[1] == 1;
    case AnimationProperty::kRotate:
      return std::fmod(keyframe.numbers[0], 360) == 0;
    case AnimationProperty::kTrim:
      return keyframe.numbers[0] == 0 && keyframe.numbers[1] == 1;
    case AnimationProperty::kDashOffset:
      return keyframe.numbers[0] == 0;
    case AnimationProperty::kPath:
    case AnimationProperty::kClip:
    case AnimationProperty::kFill:
    case AnimationProperty::kStroke:
    case AnimationProperty::kStopColor:
    case AnimationProperty::kStopOffset:
      return true;
  }
  return true;
}

class AssetChecker {
 public:
  AssetChecker(ManifestContext& context,
               const base::JsonValue::Object& manifest)
      : context_(&context), contract_(context.contract) {
    absl::StatusOr<std::map<std::string, ResolvedIcon>> icons =
        ResolveIcons(*context.files, *context.contract);
    if (icons.ok()) {
      icons_ = std::move(*icons);
    }
    if (const base::JsonValue::Object* decorations =
            AsObject(Member(manifest, "decorations"))) {
      for (const base::JsonMember& decoration : *decorations) {
        if (const std::string* path = AsString(&decoration.value)) {
          decoration_paths_[decoration.key] = *path;
        }
      }
    }
  }

  void Check(const AnimationSet& animations) {
    for (const auto& [name, slot] : animations) {
      const AnimationSlot& info = contract_->animation_slots.at(name);
      CheckAnimation(name, info, slot.main, false);
      if (slot.reduced.has_value()) {
        CheckAnimation(name, info, *slot.reduced, true);
      }
      if (slot.tv.has_value()) {
        CheckAnimation(name, info, *slot.tv, false);
      }
    }
  }

 private:
  void Error(std::string rule, const std::string& pointer,
             std::string message) {
    context_->Error(std::move(rule), pointer, std::move(message));
  }

  void CheckAnimation(const std::string& slot, const AnimationSlot& info,
                      const AnimationSpec& animation, bool reduced) {
    std::set<std::string> seen;
    for (const TrackSpec& track : animation.tracks) {
      const std::string key = absl::StrCat(
          track.target, "/", PropertyName(track.property), "/", track.stop);
      if (!seen.insert(key).second) {
        Error("theme.animation.track", track.pointer,
              absl::StrCat("two tracks animate ", PropertyName(track.property),
                           " of ", track.target));
      }
      if (!CheckTarget(slot, info, track)) {
        continue;
      }
      if (track.property == AnimationProperty::kPath ||
          track.property == AnimationProperty::kClip) {
        CheckMorph(slot, info, track);
      }
      if (!animation.is_loop) {
        CheckRest(slot, info, track, reduced);
      }
    }
  }

  bool CheckTarget(const std::string& slot, const AnimationSlot& info,
                   const TrackSpec& track) {
    const std::string pointer = Child(track.pointer, "target");
    const std::string kind = TargetKind(track.target);
    if (kind.empty() || !info.targets.contains(kind)) {
      Error("theme.animation.target", pointer,
            absl::StrCat(slot, " cannot animate ", track.target));
      return false;
    }
    if (IsVectorProperty(track.property) && kind != "icon" &&
        kind != "icon.part" && kind != "decoration") {
      Error("theme.animation.target", pointer,
            absl::StrCat(PropertyName(track.property),
                         " acts on vector content, and ", track.target,
                         " is not"));
      return false;
    }
    const std::string name = track.target.substr(track.target.find('.') + 1);
    if (kind == "decoration" && !decoration_paths_.contains(name)) {
      Error("theme.animation.target", pointer,
            absl::StrCat("the theme has no decoration ", name));
      return false;
    }
    if (kind == "region" && !contract_->layout_regions.contains(name)) {
      Error("theme.animation.target", pointer,
            absl::StrCat("the contract has no region ", name));
      return false;
    }
    if (kind == "icon.part" && !IconsHavePart(info, name)) {
      Error("theme.animation.target", pointer,
            absl::StrCat("no icon of ", slot, " has a part ", name));
      return false;
    }
    return true;
  }

  bool IconsHavePart(const AnimationSlot& info, const std::string& part) {
    bool known = false;
    for (const std::string& icon : info.icons) {
      const Shapes* shapes = IconShapes(icon);
      if (shapes == nullptr) {
        continue;
      }
      known = true;
      if (shapes->contains(part)) {
        return true;
      }
    }
    return !known;
  }

  const Shapes* ShapesFor(const std::string& key, const std::string* svg) {
    const auto cached = shapes_.find(key);
    if (cached != shapes_.end()) {
      return cached->second.has_value() ? &*cached->second : nullptr;
    }
    std::optional<Shapes>& slot = shapes_[key];
    if (svg != nullptr) {
      absl::StatusOr<SvgIcon> icon = ReadSvgIcon(*svg);
      if (icon.ok()) {
        slot = ShapesOf(*icon);
      }
    }
    return slot.has_value() ? &*slot : nullptr;
  }

  const Shapes* IconShapes(const std::string& name) {
    const auto found = icons_.find(name);
    return ShapesFor(absl::StrCat("icon:", name),
                     found == icons_.end() ? nullptr : &found->second.svg);
  }

  const Shapes* DecorationShapes(const std::string& name) {
    const auto path = decoration_paths_.find(name);
    if (path == decoration_paths_.end()) {
      return nullptr;
    }
    const auto file = context_->files->find(path->second);
    return ShapesFor(absl::StrCat("decoration:", name),
                     file == context_->files->end() ? nullptr : &file->second);
  }

  void CheckMorph(const std::string& slot, const AnimationSlot& info,
                  const TrackSpec& track) {
    SourceList sources;
    for (size_t index = 0; index < track.keyframes.size(); ++index) {
      if (!AddSources(slot, info, track, index, sources)) {
        return;
      }
    }
    CompareSources(track, sources);
  }

  static void Add(SourceList& sources, const std::string& name,
                  const Shapes* shapes) {
    if (std::ranges::none_of(sources, [&](const auto& source) {
          return source.first == name;
        })) {
      sources.emplace_back(name, shapes);
    }
  }

  bool AddSources(const std::string& slot, const AnimationSlot& info,
                  const TrackSpec& track, size_t index, SourceList& sources) {
    const bool is_clip = track.property == AnimationProperty::kClip;
    const std::string& name = track.keyframes[index].text;
    const std::string pointer =
        Child(Child(Child(track.pointer, "keyframes"), index), "value");
    if (name == kFrom || name == kTo) {
      if (is_clip || info.icons.empty()) {
        Error("theme.animation.source", pointer,
              absl::StrCat(
                  name, " names an icon of the slot, and ",
                  is_clip ? "a clip takes a decoration" : slot + " has none"));
        return false;
      }
      for (const std::string& icon : info.icons) {
        Add(sources, icon, IconShapes(icon));
      }
      return true;
    }
    if (slot == "volume") {
      Error("theme.animation.source", pointer,
            "volume morphs between from and to only");
      return false;
    }
    if (decoration_paths_.contains(name)) {
      Add(sources, name, DecorationShapes(name));
    } else if (!is_clip && contract_->replaceable_icons.contains(name)) {
      Add(sources, name, IconShapes(name));
    } else {
      Error("theme.animation.source", pointer,
            absl::StrCat(name, is_clip ? " is not a decoration of the theme"
                                       : " is neither an icon the theme may "
                                         "replace nor one of its "
                                         "decorations"));
      return false;
    }
    return true;
  }

  void CompareSources(const TrackSpec& track, const SourceList& sources) {
    const std::string pointer = Child(track.pointer, "keyframes");
    for (const auto& [name, shapes] : sources) {
      if (shapes == nullptr) {
        return;
      }
      for (const auto& [part, shape] : *shapes) {
        if (SegmentCount(shape) > kMaxMorphSegments) {
          Error("theme.animation.morph.limit", pointer,
                absl::StrCat("part ", part, " of ", name, " has more than ",
                             kMaxMorphSegments, " segments to morph"));
          return;
        }
      }
    }
    for (size_t index = 1; index < sources.size(); ++index) {
      const std::string difference =
          Difference(*sources.front().second, *sources[index].second);
      if (!difference.empty()) {
        Error("theme.animation.topology", pointer,
              absl::StrCat(sources.front().first, " and ", sources[index].first,
                           " do not morph: ", difference));
        return;
      }
    }
  }

  static std::string Difference(const Shapes& first, const Shapes& second) {
    for (const auto& [part, shape] : first) {
      const auto other = second.find(part);
      if (other == second.end()) {
        return absl::StrCat("part ", part, " is missing from the other");
      }
      if (shape != other->second) {
        return absl::StrCat("part ", part,
                            " has a different number of subpaths, segments or "
                            "closure");
      }
    }
    for (const auto& [part, shape] : second) {
      if (!first.contains(part)) {
        return absl::StrCat("part ", part, " is missing from the first");
      }
    }
    return {};
  }

  void CheckRest(const std::string& slot, const AnimationSlot& info,
                 const TrackSpec& track, bool reduced) {
    const RestEnds ends = RestFor(slot, info, track.target);
    const std::string kind = TargetKind(track.target);
    const bool is_icon = kind == "icon" || kind == "icon.part";
    CheckEnd(track, track.keyframes.front(), ends.start && !reduced, true,
             is_icon, info);
    CheckEnd(track, track.keyframes.back(), ends.end, false, is_icon, info);
  }

  void CheckEnd(const TrackSpec& track, const KeyframeSpec& keyframe,
                bool required, bool is_start, bool is_icon,
                const AnimationSlot& info) {
    if (!required) {
      return;
    }
    const std::string pointer =
        Child(Child(Child(track.pointer, "keyframes"),
                    is_start ? 0 : track.keyframes.size() - 1),
              "value");
    if (track.property == AnimationProperty::kPath) {
      if (!is_icon || info.icons.empty()) {
        return;
      }
      const std::string& icon =
          is_start ? info.icons.front() : info.icons.back();
      const std::string_view reserved = is_start ? kFrom : kTo;
      if (keyframe.text != reserved && keyframe.text != icon) {
        Error("theme.animation.rest", pointer,
              absl::StrCat("the ", is_start ? "first" : "last",
                           " keyframe takes the outline of ", icon, " (",
                           reserved, ") so the state is drawn at rest"));
      }
      return;
    }
    if (!IsRestingValue(keyframe, track.property)) {
      Error("theme.animation.rest", pointer,
            absl::StrCat("the ", is_start ? "first" : "last", " keyframe of a ",
                         PropertyName(track.property),
                         " track leaves the target off rest in a state that "
                         "draws it"));
    }
  }

  ManifestContext* context_;
  const Contract* contract_;
  std::map<std::string, ResolvedIcon> icons_;
  std::map<std::string, std::string> decoration_paths_;
  std::map<std::string, std::optional<Shapes>> shapes_;
};

}

void CheckAnimationAssets(ManifestContext& context,
                          const base::JsonValue::Object& manifest,
                          const AnimationSet& animations) {
  AssetChecker(context, manifest).Check(animations);
}

}
