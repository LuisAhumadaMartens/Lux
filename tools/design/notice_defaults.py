from error_defaults import cpp_channel, cpp_number

LENGTHS = {
    "inset": 16, "max-width": 400, "gap": 9, "font-size": 13, "padding-block": 9,
    "padding-inline": 12, "radius": 12, "shadow-offset": 8, "shadow-blur": 26, "icon-size": 19,
    "close-size": 18, "close-icon-size": 16, "close-hit-inset": 14, "portrait-inset": 12,
    "compact-inset": 8, "compact-font-size": 12, "compact-padding-block": 7,
    "compact-padding-inline": 10, "compact-radius": 10, "short-font-size": 11.5,
    "tiny-padding-block": 5, "tiny-padding-inline": 8, "tiny-font-size": 10.5,
}
NUMBERS = {"leading": 1.35, "close-opacity": 0.7}
MOTION = {"enter-ms": 200, "enter-offset": 10, "leave-ms": 120, "leave-offset": 6}
COLOURS = {
    "surface": (14, 17, 30, 0.93),
    "text": (255, 255, 255, 1),
    "shadow": (0, 0, 0, 0.38),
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
                        **LENGTHS, **NUMBERS, **MOTION}.items():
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
