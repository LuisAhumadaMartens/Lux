import json

from error_defaults import cpp_channel, cpp_number

SOURCE_PATH = "ui/up_next.json"
HEADER_PATH = "antumbra/desktop_ui/internal_include/lux/desktop_ui/up_next_style.h"


def load(root):
    return json.loads((root / SOURCE_PATH).read_text(encoding="utf-8"))


def css_properties(values):
    properties = {
        f'--lux-up-next-{name.replace("_", "-")}': f"{length}px"
        for name, length in values["lengths"].items()
    }
    properties.update({
        f'--lux-up-next-{name.replace("_", "-")}-colour': colour
        for name, colour in values["colours"].items()
    })
    return properties


def rgba(colour):
    if colour.startswith("#"):
        digits = colour[1:]
        if len(digits) == 3:
            digits = "".join(digit * 2 for digit in digits)
        return (*(int(digits[index:index + 2], 16) for index in (0, 2, 4)), 1)
    channels, _, alpha = colour.removeprefix("rgb(").removesuffix(")").partition("/")
    return (*(int(channel) for channel in channels.split()), float(alpha.strip().rstrip("%")) / 100)


def cpp_name(name):
    return "kUpNext" + "".join(word.title() for word in name.split("_"))


def wrap_initialiser(prefix, parts):
    lines = [prefix + parts[0]]
    for index, part in enumerate(parts[1:], start=1):
        closing = "};" if index == len(parts) - 1 else ","
        if len(f"{lines[-1]}, {part}{closing}") > 80:
            lines[-1] += ","
            lines.append(" " * len(prefix) + part)
        else:
            lines[-1] += f", {part}"
    lines[-1] += "};"
    return lines


def render_header(values):
    lines = [
        "#ifndef LUX_DESKTOP_UI_UP_NEXT_STYLE_H_",
        "#define LUX_DESKTOP_UI_UP_NEXT_STYLE_H_",
        "",
        '#include "lux/desktop_ui/geometry.h"',
        "",
        "namespace lux::desktop_ui {",
        "",
    ]
    for name, length in values["lengths"].items():
        lines.append(f"inline constexpr float {cpp_name(name)} = {cpp_number(length)};")
    lines.append("")
    for name, colour in values["colours"].items():
        red, green, blue, alpha = rgba(colour)
        parts = [*map(cpp_channel, (red, green, blue)), cpp_number(alpha)]
        lines.extend(wrap_initialiser(f"inline constexpr Rgba {cpp_name(name)}Colour{{", parts))
    lines.extend(["", "}", "", "#endif", ""])
    return "\n".join(lines)
