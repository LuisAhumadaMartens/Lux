import json

from error_defaults import cpp_number

HEADER_PATH = "antumbra/desktop_ui/internal_include/lux/desktop_ui/skip_style.h"
WEB_PATH = "web/generated/skip_style.mjs"

SIZES = {"wide": 72, "edge": 64, "statistics": 62, "smallest": 24}
PLACES = {
    "upright_side": 0.19,
    "narrow_clearance": 14,
    "statistics_top": 0.52,
    "upright_statistics_top": 0.64,
    "statistics_overlap": 6,
}
TYPE = {
    "number": 0.5,
    "disc_number": 0.32,
    "inner": 0.27,
    "disc_inner": 0.2,
    "long_number": 0.82,
    "long_above": 99,
}
RING = {"disc_ring": 0.76, "ring_lift": round(1.3 / 24, 6), "ring_box": 24, "halo_bleed": 4}
HALO = {"layers": 18, "widening": 8, "step": 0.45, "opacity": 0.003, "opacity_step": 0.0011}
STROKES = (
    {"bar_up_to": 4, "ring": 1.55, "weight": 600},
    {"bar_up_to": 5, "ring": 1.8, "weight": 700},
    {"bar_up_to": 6, "ring": 2.05, "weight": 700},
    {"bar_up_to": None, "ring": 2.05, "weight": 800},
)
MOTION = {"list_arrival": 18, "drawer_arrival": 46, "sheet_scale": 0.9, "nudge": 9, "turn_degrees": 48}
TIMES_MS = {"arrive": 160, "fade": 200, "turn": 420, "nudge": 340, "leave": 220}
EASINGS = {"arrive": (0.2, 0.9, 0.25, 1), "beat": (0.3, 0, 0.2, 1), "fade": (0.25, 0.1, 0.25, 1)}
BEAT_PEAK = 0.4
SHADOW = {"offset": 3, "blur": 10, "alpha": 0.4}
CSS = {
    "color": "rgb(255 255 255)",
    "halo-color": "rgb(0 0 0)",
    "disc-color": "rgb(16 18 30 / 62%)",
    "glass-border": "1px solid rgb(255 255 255 / 16%)",
    "glass-blur": "16px",
    "tracking": "-0.02em",
    "edge-shadow": "0 0 1px rgb(0 0 0 / 25%)",
}
DESKTOP = {"shadow_sigma": 2.5, "heavy_strike": 0.020833, "heavy_weight": 800}


def camel(name):
    head, *rest = name.split("_")
    return head + "".join(word.title() for word in rest)


def pascal(name):
    return "".join(word.title() for word in name.split("_"))


def render_css():
    properties = dict(CSS)
    properties.update({
        "shadow": f"0 {SHADOW['offset']}px {SHADOW['blur']}px rgb(0 0 0 / {SHADOW['alpha']:.0%})",
        "list-arrival": f"{MOTION['list_arrival']}px",
        "list-arrival-back": f"-{MOTION['list_arrival']}px",
        "drawer-arrival": f"{MOTION['drawer_arrival']}px",
        "drawer-arrival-back": f"-{MOTION['drawer_arrival']}px",
        "long-number-size": f"{TYPE['long_number']}em",
    })
    return "".join(f"  --lux-skip-{name}: {value};\n" for name, value in properties.items())


def web_values():
    groups = {**SIZES, **PLACES, **TYPE, **RING, **MOTION}
    values = {camel(name): value for name, value in groups.items()}
    values["halo"] = {camel(name): value for name, value in HALO.items()}
    values["strokes"] = [{camel(name): value for name, value in stroke.items()} for stroke in STROKES]
    values["times"] = TIMES_MS
    values["easings"] = {name: list(curve) for name, curve in EASINGS.items()}
    values["beatPeak"] = BEAT_PEAK
    return values


def render_web():
    body = json.dumps(web_values(), indent=2)
    return f"export const SKIP_STYLE = {body};\n"


def number(name, value):
    if isinstance(value, int) and name in ("layers", "long_above", "heavy_weight"):
        return f"inline constexpr int kSkip{pascal(name)} = {value};"
    return f"inline constexpr float kSkip{pascal(name)} = {cpp_number(value)};"


def render_header():
    lines = [
        "#ifndef LUX_DESKTOP_UI_SKIP_STYLE_H_",
        "#define LUX_DESKTOP_UI_SKIP_STYLE_H_",
        "",
        "#include <array>",
        "#include <cstdint>",
        "#include <numbers>",
        "",
        '#include "lux/desktop_ui/geometry.h"',
        "",
        "namespace lux::desktop_ui {",
        "",
    ]
    lines += [number(f"{name}_size", value) for name, value in SIZES.items()]
    lines += [number(name, value) for group in (PLACES, TYPE, RING, DESKTOP) for name, value in group.items()]
    lines += [number(f"halo_{name}" if name != "layers" else "layers", value) for name, value in HALO.items()]
    lines += [number(name, value) for name, value in MOTION.items() if name != "turn_degrees"]
    lines += [
        f"inline constexpr float kSkipTurnRadians = {cpp_number(MOTION['turn_degrees'])} * std::numbers::pi_v<float> / 180;",
        number("beat_peak", BEAT_PEAK),
        number("shadow_offset", SHADOW["offset"]),
    ]
    lines += [
        f"inline constexpr std::int64_t kSkip{pascal(name)}Us = {value * 1000:,};".replace(",", "'")
        for name, value in TIMES_MS.items() if name != "leave"
    ]
    lines.append("")
    for name, (x1, y1, x2, y2) in EASINGS.items():
        lines += [
            f"inline constexpr CubicBezier kSkip{pascal(name)}Ease{{",
            f"    .x1 = {x1}, .y1 = {y1}, .x2 = {x2}, .y2 = {y2}}};",
        ]
    lines += [
        "",
        "struct SkipStroke {",
        "  float bar_up_to = 0;",
        "  float ring = 0;",
        "  int weight = 0;",
        "};",
        "",
        f"inline constexpr std::array<SkipStroke, {len(STROKES)}> kSkipStrokes{{{{",
    ]
    for stroke in STROKES:
        limit = stroke["bar_up_to"] if stroke["bar_up_to"] is not None else 1000
        lines.append(
            f"    {{.bar_up_to = {limit}, .ring = {cpp_number(stroke['ring'])}, .weight = {stroke['weight']}}},")
    lines += [
        "}};",
        "",
        "inline constexpr Rgba kSkipColour{1, 1, 1, 1};",
        "inline constexpr Rgba kSkipHaloColour{0, 0, 0, 1};",
        f"inline constexpr Rgba kSkipShadowColour{{0, 0, 0, {cpp_number(SHADOW['alpha'])}}};",
        "",
        "}",
        "",
        "#endif",
        "",
    ]
    return "\n".join(lines)
