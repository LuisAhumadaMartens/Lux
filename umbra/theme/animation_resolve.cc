#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "animation_spec.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "resolver_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr int kMaxRefineDepth = 6;
constexpr double kRefineMargin = 0.5;
constexpr std::array<double, 7> kCheckFractions = {0.125, 0.25, 0.375, 0.5,
                                                   0.625, 0.75, 0.875};
constexpr double kFlashSwing = 0.1;
constexpr double kFlashSwingTolerance = 1e-9;
constexpr double kFlashWindowMs = 1000;
constexpr double kFlashWindowToleranceMs = 1e-6;
constexpr int64_t kSampleStepMs = 2;
constexpr int64_t kLoopHorizonMs = 3000;
constexpr double kGraphicContrast = 3;
constexpr const char* kLoopBackground = "color.surface.base";

struct Sample {
  double time = 0;
  Rgba colour;
};

struct Instant {
  double time = 0;
  double position = 0;
};

Rgba Mix(const Rgba& first, const Rgba& second, double amount) {
  return Rgba{.red = first.red + ((second.red - first.red) * amount),
              .green = first.green + ((second.green - first.green) * amount),
              .blue = first.blue + ((second.blue - first.blue) * amount),
              .alpha = first.alpha + ((second.alpha - first.alpha) * amount)};
}

double Luminance(const Rgba& colour, Palette palette) {
  Rgba shown = ToExtendedSrgb(colour, palette);
  const double alpha = std::clamp(shown.alpha, 0.0, 1.0);
  shown.red *= alpha;
  shown.green *= alpha;
  shown.blue *= alpha;
  shown.alpha = 1;
  return std::clamp(RelativeLuminance(shown), 0.0, 1.0);
}

double Luminance(const Rgba& foreground, const Rgba& background,
                 Palette palette) {
  const Rgba base = ToExtendedSrgb(background, palette);
  const double base_alpha = std::clamp(base.alpha, 0.0, 1.0);
  const Rgba top = ToExtendedSrgb(foreground, palette);
  const double alpha = std::clamp(top.alpha, 0.0, 1.0);
  const Rgba shown{
      .red = (top.red * alpha) + (base.red * base_alpha * (1 - alpha)),
      .green = (top.green * alpha) + (base.green * base_alpha * (1 - alpha)),
      .blue = (top.blue * alpha) + (base.blue * base_alpha * (1 - alpha)),
      .alpha = 1};
  return std::clamp(RelativeLuminance(shown), 0.0, 1.0);
}

class Resolver {
 public:
  Resolver(const std::map<std::string, Candidate>& tokens, Palette palette,
           std::vector<Diagnostic>& diagnostics)
      : tokens_(&tokens), palette_(palette), diagnostics_(&diagnostics) {}

  [[nodiscard]] bool Succeeded() const { return ok_; }

  std::optional<ResolvedAnimation> Resolve(const std::string& slot,
                                           const AnimationSpec& spec) {
    ResolvedAnimation result;
    result.slot = slot;
    result.is_loop = spec.is_loop;
    result.alternate = spec.alternate;
    result.duration_ms = spec.duration_ms;
    result.delay_ms = spec.delay_ms;
    bool valid = true;
    for (const TrackSpec& track : spec.tracks) {
      std::optional<ResolvedTrack> resolved = ResolveTrack(track);
      if (resolved.has_value()) {
        result.tracks.push_back(std::move(*resolved));
      } else {
        valid = false;
      }
    }
    if (!valid) {
      return std::nullopt;
    }
    valid = CheckFlashes(spec, result);
    if (spec.is_loop) {
      valid = CheckLoopContrast(spec) && valid;
    }
    if (!valid) {
      return std::nullopt;
    }
    return result;
  }

 private:
  void Error(std::string rule, const std::string& pointer,
             std::string message) {
    ok_ = false;
    Report(*diagnostics_, Severity::kError, std::move(rule),
           std::string(kManifestFile), pointer, std::move(message));
  }

  [[nodiscard]] const Candidate* Token(const std::string& name) const {
    const auto found = tokens_->find(name);
    return found == tokens_->end() ? nullptr : &found->second;
  }

  std::optional<ResolvedEasing> ResolveEasing(const EasingSpec& spec,
                                              const std::string& pointer) {
    ResolvedEasing easing;
    switch (spec.kind) {
      case EasingSpec::Kind::kLinear:
        return easing;
      case EasingSpec::Kind::kCurve:
        easing.kind = EasingKind::kCurve;
        easing.curve = spec.curve;
        return easing;
      case EasingSpec::Kind::kSpring:
        easing.kind = EasingKind::kSamples;
        easing.samples = SampleSpring(spec.stiffness, spec.damping, spec.mass);
        return easing;
      case EasingSpec::Kind::kToken:
        break;
    }
    const Candidate* token = Token(spec.token);
    const base::JsonValue::Array* array =
        token == nullptr || token->type != "cubicBezier"
            ? nullptr
            : AsArray(&token->value);
    if (array == nullptr || array->size() != 4) {
      Error("theme.animation.token", pointer,
            absl::StrCat(spec.token, " is not a cubicBezier token"));
      return std::nullopt;
    }
    easing.kind = EasingKind::kCurve;
    for (size_t index = 0; index < 4; ++index) {
      const std::optional<double> number = AsNumber(&(*array)[index]);
      if (!number.has_value()) {
        Error("theme.animation.token", pointer,
              absl::StrCat(spec.token, " is not a cubicBezier token"));
        return std::nullopt;
      }
      easing.curve.at(index) = *number;
    }
    if (easing.curve[0] < 0 || easing.curve[0] > 1 || easing.curve[2] < 0 ||
        easing.curve[2] > 1) {
      Error("theme.animation.token", pointer,
            absl::StrCat(spec.token, " has a Bézier abscissa outside 0 to 1"));
      return std::nullopt;
    }
    return easing;
  }

  std::optional<Colour> TokenColour(const std::string& name,
                                    const std::string& pointer) {
    const Candidate* token = Token(name);
    if (token == nullptr || token->type != "color") {
      Error("theme.animation.token", pointer,
            absl::StrCat(name, " is not a colour token"));
      return std::nullopt;
    }
    const absl::StatusOr<Colour> colour = ReadColour(token->value);
    if (!colour.ok()) {
      Error("theme.animation.token", pointer,
            absl::StrCat(name, " is not a colour token"));
      return std::nullopt;
    }
    return *colour;
  }

  std::optional<ResolvedTrack> ResolveTrack(const TrackSpec& spec) {
    ResolvedTrack track;
    track.target = spec.target;
    track.property = spec.property;
    track.origin = spec.origin;
    track.stop = spec.stop;
    track.stagger_ms = spec.stagger_ms;
    track.bottom_height = spec.bottom_height;
    std::vector<ResolvedEasing> easings;
    for (size_t index = 0; index < spec.keyframes.size(); ++index) {
      std::optional<ResolvedEasing> easing = ResolveEasing(
          spec.keyframes[index].easing,
          Child(Child(Child(spec.pointer, "keyframes"), index), "easing"));
      if (!easing.has_value()) {
        return std::nullopt;
      }
      easings.push_back(std::move(*easing));
    }
    if (IsColourProperty(spec.property)) {
      return ResolveColourTrack(spec, easings, std::move(track));
    }
    for (size_t index = 0; index < spec.keyframes.size(); ++index) {
      const KeyframeSpec& keyframe = spec.keyframes[index];
      ResolvedKeyframe resolved;
      resolved.offset = keyframe.at;
      resolved.numbers = keyframe.numbers;
      resolved.source = keyframe.text;
      if (index + 1 < spec.keyframes.size()) {
        resolved.easing = easings[index];
      }
      track.keyframes.push_back(std::move(resolved));
    }
    return track;
  }

  [[nodiscard]] Rgba PathColour(const Colour& first, const Colour& second,
                                double progress) const {
    if (progress <= 0) {
      return MapColour(first, palette_);
    }
    if (progress >= 1) {
      return MapColour(second, palette_);
    }
    return MapColour(MixOklch(first, second, progress), palette_);
  }

  [[nodiscard]] bool Refine(const std::function<Rgba(double)>& exact,
                            const Sample& first, const Sample& second,
                            int depth, std::vector<Sample>& out) const {
    double worst = 0;
    for (const double fraction : kCheckFractions) {
      const double time = first.time + ((second.time - first.time) * fraction);
      const Rgba wanted = exact(time);
      const Rgba mixed = Mix(first.colour, second.colour, fraction);
      worst = std::max({worst, DeltaEok(wanted, mixed, palette_),
                        std::abs(wanted.alpha - mixed.alpha)});
    }
    if (worst <= kColourTolerance * kRefineMargin) {
      return true;
    }
    if (depth >= kMaxRefineDepth) {
      return worst <= kColourTolerance;
    }
    const double time = (first.time + second.time) / 2;
    const Sample middle{.time = time, .colour = exact(time)};
    if (!Refine(exact, first, middle, depth + 1, out)) {
      return false;
    }
    out.push_back(middle);
    return Refine(exact, middle, second, depth + 1, out);
  }

  std::optional<ResolvedTrack> ResolveColourTrack(
      const TrackSpec& spec, const std::vector<ResolvedEasing>& easings,
      ResolvedTrack track) {
    std::vector<Colour> colours;
    for (size_t index = 0; index < spec.keyframes.size(); ++index) {
      std::optional<Colour> colour = TokenColour(
          spec.keyframes[index].text,
          Child(Child(Child(spec.pointer, "keyframes"), index), "value"));
      if (!colour.has_value()) {
        return std::nullopt;
      }
      colours.push_back(*colour);
    }
    const auto push = [&track](double offset, const Rgba& colour) {
      ResolvedKeyframe keyframe;
      keyframe.offset = offset;
      keyframe.colour = colour;
      track.keyframes.push_back(std::move(keyframe));
    };
    push(0, MapColour(colours.front(), palette_));
    for (size_t index = 0; index + 1 < spec.keyframes.size(); ++index) {
      const double start = spec.keyframes[index].at;
      const double span = spec.keyframes[index + 1].at - start;
      const Colour& from = colours[index];
      const Colour& to = colours[index + 1];
      const ResolvedEasing& easing = easings[index];
      const std::function<Rgba(double)> exact = [&](double time) {
        return PathColour(from, to,
                          std::clamp(EvaluateEasing(easing, time), 0.0, 1.0));
      };
      const Sample first{.time = 0, .colour = exact(0)};
      const Sample last{.time = 1, .colour = exact(1)};
      std::vector<Sample> inner;
      if (!Refine(exact, first, last, 0, inner)) {
        Error("theme.animation.colour",
              Child(Child(spec.pointer, "keyframes"), index),
              absl::StrCat("the easing between these keyframes bends too "
                           "sharply to sample within ",
                           kColourTolerance, " of the colour path"));
        return std::nullopt;
      }
      for (const Sample& sample : inner) {
        push(start + (span * sample.time), sample.colour);
      }
      push(spec.keyframes[index + 1].at, last.colour);
    }
    return track;
  }

  [[nodiscard]] double ValueAt(const ResolvedTrack& track,
                               double position) const {
    const std::vector<ResolvedKeyframe>& frames = track.keyframes;
    size_t index = 0;
    while (index + 2 < frames.size() && position > frames[index + 1].offset) {
      ++index;
    }
    const ResolvedKeyframe& first = frames[index];
    const ResolvedKeyframe& second = frames[index + 1];
    const double span = second.offset - first.offset;
    const double local =
        span <= 0 ? 1 : std::clamp((position - first.offset) / span, 0.0, 1.0);
    const double progress = EvaluateEasing(first.easing, local);
    if (track.property == AnimationProperty::kOpacity) {
      return first.numbers[0] +
             ((second.numbers[0] - first.numbers[0]) * progress);
    }
    return Luminance(Mix(first.colour, second.colour, local), palette_);
  }

  static int64_t CountFlashes(const std::vector<Instant>& instants,
                              const std::vector<double>& series,
                              bool include_tail) {
    constexpr double swing = kFlashSwing - kFlashSwingTolerance;
    std::vector<double> changes;
    if (series.size() < 2) {
      return 0;
    }
    double low = series.front();
    double high = series.front();
    double low_time = 0;
    double high_time = 0;
    double extreme = 0;
    double extreme_time = 0;
    int direction = 0;
    for (size_t index = 1; index < series.size(); ++index) {
      const double value = series[index];
      const double time = instants[index].time;
      if (direction == 0) {
        if (value > high) {
          high = value;
          high_time = time;
        }
        if (value < low) {
          low = value;
          low_time = time;
        }
        if (high - low >= swing) {
          direction = high_time > low_time ? 1 : -1;
          extreme = value;
          extreme_time = time;
        }
        continue;
      }
      if (value * direction > extreme * direction) {
        extreme = value;
        extreme_time = time;
      } else if ((extreme - value) * direction >= swing) {
        changes.push_back(extreme_time);
        extreme = value;
        extreme_time = time;
        direction = -direction;
      }
    }
    if (include_tail && direction != 0) {
      changes.push_back(extreme_time);
    }
    return MostFlashesInAWindow(changes);
  }

  static int64_t MostFlashesInAWindow(const std::vector<double>& changes) {
    int64_t worst = 0;
    for (size_t start = 0; start < changes.size(); ++start) {
      int64_t inside = 0;
      for (size_t index = start; index < changes.size() &&
                                 changes[index] - changes[start] <
                                     kFlashWindowMs - kFlashWindowToleranceMs;
           ++index) {
        ++inside;
      }
      worst = std::max(worst, inside / 2);
    }
    return worst;
  }

  static double Position(int64_t time, const AnimationSpec& spec,
                         int64_t period) {
    const auto length = static_cast<double>(spec.duration_ms);
    if (!spec.is_loop) {
      return std::clamp(static_cast<double>(time) / length, 0.0, 1.0);
    }
    double position = static_cast<double>(time % period) / length;
    if (position > 1) {
      position = 2 - position;
    }
    return position;
  }

  static std::vector<Instant> Instants(const ResolvedTrack& track,
                                       const AnimationSpec& spec,
                                       int64_t period, int64_t horizon) {
    std::vector<Instant> instants;
    const auto length = static_cast<double>(spec.duration_ms);
    for (int64_t pass = 0; pass * spec.duration_ms < horizon; ++pass) {
      const bool backwards = spec.alternate && pass % 2 == 1;
      const auto start = static_cast<double>(pass * spec.duration_ms);
      const size_t count = track.keyframes.size();
      for (size_t index = 0; index < count; ++index) {
        const double offset =
            track.keyframes[backwards ? count - 1 - index : index].offset;
        const double elapsed = backwards ? 1 - offset : offset;
        instants.push_back(
            Instant{.time = start + (elapsed * length), .position = offset});
      }
    }
    for (int64_t time = 0; time <= horizon; time += kSampleStepMs) {
      instants.push_back(Instant{.time = static_cast<double>(time),
                                 .position = Position(time, spec, period)});
    }
    std::ranges::stable_sort(instants, {}, &Instant::time);
    return instants;
  }

  bool CheckFlashes(const AnimationSpec& spec,
                    const ResolvedAnimation& animation) {
    bool valid = true;
    const int64_t period = spec.duration_ms * (spec.alternate ? 2 : 1);
    int64_t horizon = spec.duration_ms;
    if (spec.is_loop) {
      horizon = period * std::max<int64_t>(2, (kLoopHorizonMs / period) + 2);
    }
    for (size_t index = 0; index < animation.tracks.size(); ++index) {
      const ResolvedTrack& track = animation.tracks[index];
      if (track.property != AnimationProperty::kOpacity &&
          !IsColourProperty(track.property)) {
        continue;
      }
      const std::vector<Instant> instants =
          Instants(track, spec, period, horizon);
      std::vector<double> series;
      series.reserve(instants.size());
      for (const Instant& instant : instants) {
        series.push_back(ValueAt(track, instant.position));
      }
      if (CountFlashes(instants, series, !spec.is_loop) >
          kMaxFlashesPerSecond) {
        Error("theme.animation.flash",
              Child(spec.tracks[index].pointer, "keyframes"),
              absl::StrCat("the ", PropertyName(track.property), " of ",
                           track.target, " flashes more than ",
                           kMaxFlashesPerSecond, " times a second"));
        valid = false;
      }
    }
    return valid;
  }

  bool CheckLoopContrast(const AnimationSpec& spec) {
    const Candidate* background = Token(kLoopBackground);
    if (background == nullptr || background->colours.empty()) {
      return true;
    }
    bool valid = true;
    for (const TrackSpec& track : spec.tracks) {
      if (!IsColourProperty(track.property)) {
        continue;
      }
      for (size_t index = 0; index < track.keyframes.size(); ++index) {
        const Candidate* token = Token(track.keyframes[index].text);
        if (token == nullptr || token->colours.empty()) {
          continue;
        }
        for (const Palette palette : kPalettes) {
          const auto at = static_cast<size_t>(palette);
          const Rgba& surface = background->colours.front().at(at);
          const double ratio = ContrastRatio(
              Luminance(token->colours.front().at(at), surface, palette),
              Luminance(surface, palette));
          if (ratio < kGraphicContrast) {
            Error(
                "theme.animation.contrast",
                Child(Child(Child(track.pointer, "keyframes"), index), "value"),
                absl::StrCat(track.keyframes[index].text, " is below 3:1 on ",
                             kLoopBackground, " in the ", PaletteName(palette),
                             " palette, and a loop has no end state to rest "
                             "on"));
            valid = false;
            break;
          }
        }
      }
    }
    return valid;
  }

  const std::map<std::string, Candidate>* tokens_;
  Palette palette_;
  std::vector<Diagnostic>* diagnostics_;
  bool ok_ = true;
};

}

bool ResolveAnimations(const ThemeData& data,
                       const std::map<std::string, Candidate>& tokens,
                       Palette palette, bool reduced_motion,
                       std::vector<Diagnostic>& diagnostics,
                       std::map<std::string, ResolvedAnimation>& animations) {
  Resolver resolver(tokens, palette, diagnostics);
  for (const auto& [slot, animation] : data.animations) {
    const AnimationSpec* spec = &animation.main;
    if (reduced_motion) {
      if (!animation.reduced.has_value()) {
        continue;
      }
      spec = &*animation.reduced;
    }
    if (std::optional<ResolvedAnimation> resolved =
            resolver.Resolve(slot, *spec)) {
      if (!reduced_motion && animation.tv.has_value()) {
        if (auto tv = resolver.Resolve(slot, *animation.tv)) {
          resolved->tv =
              std::make_shared<const ResolvedAnimation>(std::move(*tv));
        }
      }
      animations[slot] = std::move(*resolved);
    }
  }
  return resolver.Succeeded();
}

}
