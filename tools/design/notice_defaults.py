from error_defaults import cpp_channel, cpp_number

LENGTHS = {
    "inset": 16, "max-width": 400, "gap": 9, "font-size": 13, "padding-block": 9,
    "padding-inline": 12, "radius": 12, "shadow-offset": 8, "shadow-blur": 26, "icon-size": 19,
    "close-size": 18, "close-icon-size": 16, "close-hit-inset": 14, "portrait-inset": 12,
    "compact-inset": 8, "compact-font-size": 12, "compact-padding-block": 7,
    "compact-padding-inline": 10, "compact-radius": 10, "short-font-size": 11.5,
    "tiny-padding-block": 5, "tiny-padding-inline": 8, "tiny-font-size": 10.5,
    "sheet-radius": 16, "sheet-blur": 22, "sheet-border-width": 1,
    "drawer-inset": 20, "drawer-enter-offset": 40,
    "list-padding-block": 4, "list-font-size": 15, "list-inset-inline": 36, "list-inset-block": 24,
    "list-portrait-inset": 18, "list-halo-start": 36, "list-halo-end": 120,
    "list-halo-top": 24, "list-halo-bottom": 50,
    "list-shadow-offset": 1, "list-shadow-blur": 3, "list-glow-blur": 16,
}
NUMBERS = {"leading": 1.35, "close-opacity": 0.7, "sheet-saturation": 1.65}
HALO = {"list-halo-core": 0.4, "list-halo-layers": 32}
MOTION = {"enter-ms": 200, "enter-offset": 10, "leave-ms": 120, "leave-offset": 6}
COLOURS = {
    "surface": (14, 17, 30, 0.93),
    "text": (255, 255, 255, 1),
    "shadow": (0, 0, 0, 0.38),
    "sheet-surface": (16, 18, 30, 0.68),
    "sheet-border": (255, 255, 255, 0.16),
    "drawer-surface": (8, 10, 20, 0.94),
    "list-halo": (4, 6, 14, 0.72),
    "list-shadow": (0, 0, 0, 0.8),
    "list-glow": (0, 0, 0, 0.6),
}
HEADER_PATH = "antumbra/desktop_ui/internal_include/lux/desktop_ui/notice_style.h"


def render_css():
    properties = {name: f"{size}px" for name, size in LENGTHS.items()}
    properties.update(NUMBERS)
    properties.update({
        name: f"rgb({red} {green} {blue} / {alpha:.0%})"
        for name, (red, green, blue, alpha) in COLOURS.items()
    })
    return "".join(f"  --lux-notice-{name}: {value};\n" for name, value in properties.items())


def cpp_name(name):
    return "kNotice" + "".join(word.title() for word in name.split("-"))


def render_header():
    lines = [
        "#ifndef LUX_DESKTOP_UI_NOTICE_STYLE_H_",
        "#define LUX_DESKTOP_UI_NOTICE_STYLE_H_",
        "",
        '#include "lux/desktop_ui/geometry.h"',
        "",
        "namespace lux::desktop_ui {",
        "",
    ]
    for name, value in {"compact-width": 480, "short-width": 340, "tiny-width": 240,
                        **LENGTHS, **NUMBERS, **HALO, **MOTION}.items():
        lines.append(f"inline constexpr float {cpp_name(name)} = {cpp_number(value)};")
    lines.append("")
    for name, (red, green, blue, alpha) in COLOURS.items():
        channels = ", ".join(map(cpp_channel, (red, green, blue)))
        prefix = f"inline constexpr Rgba {cpp_name(name)}{{"
        value = f"{prefix}{channels}, {cpp_number(alpha)}}};"
        if len(value) > 80:
            lines.extend([f"{prefix}{channels},", " " * len(prefix) + f"{cpp_number(alpha)}}};"])
        else:
            lines.append(value)
    lines.extend(["", "}", "", "#endif", ""])
    return "\n".join(lines)
