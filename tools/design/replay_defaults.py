import json

HEADER_PATH = "umbra/theme/internal_include/umbra/theme/replay_defaults.h"
SOURCE_PATH = "ui/replay.json"


def load(root):
    return json.loads((root / SOURCE_PATH).read_text(encoding="utf-8"))


def css_properties(values):
    properties = {}
    for size in [values["default_size"], *values["narrow_sizes"]]:
        suffix = f'-{size["below"]}' if "below" in size else ""
        for key, unit in (("target", "px"), ("icon", "px"), ("centre", "%")):
            properties[f"--lux-replay-{key}{suffix}"] = f"{size[key]}{unit}"
    shade = ", ".join(map(str, values["shade"]))
    easing = ", ".join(map(str, values["entrance_easing"]))
    properties.update({
        "--lux-replay-disc-icon": f'{values["disc_icon"]}px',
        "--lux-replay-narrow-disc-icon": f'{values["narrow_disc_icon"]}px',
        "--lux-replay-shade": f"rgba({shade})",
        "--lux-replay-foreground": values["foreground"],
        "--lux-replay-shadow": values["shadow"],
        "--lux-replay-entrance-duration": f'{values["entrance_ms"]}ms',
        "--lux-replay-entrance-scale": str(values["entrance_scale"]),
        "--lux-replay-entrance-easing": f"cubic-bezier({easing})",
    })
    return properties


def render_css(values):
    declarations = "".join(f"  {name}: {value};\n" for name, value in css_properties(values).items())
    return ":root,\n:host {\n" + declarations + "}\n"


def render_header(values):
    default = values["default_size"]
    narrow = values["narrow_sizes"]
    rows = "\n".join(
        f'    {{.below_width = {size["below"]}, .target = {size["target"]}, '
        f'.icon = {size["icon"]}, .centre_fraction = {size["centre"] / 100}F}},'
        for size in narrow)
    red, green, blue, alpha = values["shade"]
    easing = ", ".join(map(str, values["entrance_easing"]))
    micros = f'{values["entrance_ms"] * 1000:_}'.replace("_", "'")
    return f"""#ifndef UMBRA_THEME_REPLAY_DEFAULTS_H_
#define UMBRA_THEME_REPLAY_DEFAULTS_H_

#include <array>
#include <cstdint>

namespace umbra::theme {{

struct ReplaySize {{
  float below_width;
  float target;
  float icon;
  float centre_fraction;
}};

inline constexpr std::array<ReplaySize, {len(narrow)}> kNarrowReplaySizes{{{{
{rows}
}}}};
inline constexpr ReplaySize kDefaultReplaySize{{
    .below_width = 0, .target = {default["target"]}, .icon = {default["icon"]}, .centre_fraction = {default["centre"] / 100}F}};
inline constexpr float kReplayDiscIcon = {values["disc_icon"]};
inline constexpr float kNarrowReplayDiscIcon = {values["narrow_disc_icon"]};
inline constexpr std::array<float, 4> kReplayShade{{{red}.0F / 255, {green}.0F / 255,
                                                   {blue}.0F / 255, {alpha}F}};
inline constexpr std::int64_t kReplayEntranceUs = {micros};
inline constexpr float kReplayInitialScale = {values["entrance_scale"]}F;
inline constexpr std::array<double, 4> kReplayEasing{{{easing}}};

}}

#endif
"""
