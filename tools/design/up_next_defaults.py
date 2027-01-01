import json

from error_defaults import cpp_channel, cpp_number

SOURCE_PATH = "ui/up_next.json"
CARD_HEADER_PATH = "antumbra/desktop_ui/internal_include/lux/desktop_ui/up_next_style.h"
HEADER_PATH = "antumbra/desktop_ui/internal_include/lux/desktop_ui/live_ended_style.h"
LIVE_ENDED_LENGTHS = {
    "inset": "notice_inset",
    "offset": "notice_offset",
    "compact-offset": "notice_compact_offset",
    "small-offset": "notice_small_offset",
    "alone-rise": "notice_alone_rise",
    "small-alone-rise": "small_notice_alone_rise",
    "minimal-alone-rise": "minimal_notice_alone_rise",
    "font-size": "notice_size",
    "small-font-size": "small_notice_size",
    "minimal-font-size": "minimal_notice_size",
}
LIVE_ENDED_LEADING = 1.35


def load(root):
    return json.loads((root / SOURCE_PATH).read_text(encoding="utf-8"))


def css_properties(values):
    properties = {
        f'--lux-up-next-{name.replace("_", "-")}': f"{length}{'ms' if name.endswith('_ms') else 'px'}"
        for name, length in values["lengths"].items()
    }
    properties.update({
        f'--lux-up-next-{name.replace("_", "-")}': f"{number}{'em' if name.endswith('_tracking') else ''}"
        for name, number in values["numbers"].items()
    })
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


def render_card_header(values):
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
        if name not in LIVE_ENDED_LENGTHS.values():
            lines.append(f"inline constexpr float {cpp_name(name)} = {cpp_number(length)};")
    for name, number in values["numbers"].items():
        lines.append(f"inline constexpr float {cpp_name(name)} = {cpp_number(number)};")
    lines.append("")
    for name, colour in values["colours"].items():
        red, green, blue, alpha = rgba(colour)
        parts = [*map(cpp_channel, (red, green, blue)), cpp_number(alpha)]
        lines.extend(wrap_initialiser(f"inline constexpr Rgba {cpp_name(name)}Colour{{", parts))
    lines.extend(["", "}", "", "#endif", ""])
    return "\n".join(lines)


def render_header(values):
    lines = [
        "#ifndef LUX_DESKTOP_UI_LIVE_ENDED_STYLE_H_",
        "#define LUX_DESKTOP_UI_LIVE_ENDED_STYLE_H_",
        "",
        '#include "lux/desktop_ui/geometry.h"',
        "",
        "namespace lux::desktop_ui {",
        "",
    ]
    numbers = {name: values["lengths"][key] for name, key in LIVE_ENDED_LENGTHS.items()}
    numbers["leading"] = LIVE_ENDED_LEADING
    for name, value in numbers.items():
        symbol = "kLiveEnded" + "".join(word.title() for word in name.split("-"))
        lines.append(f"inline constexpr float {symbol} = {cpp_number(value)};")
    digits = values["colours"]["foreground"].removeprefix("#")
    if len(digits) == 3:
        digits = "".join(digit * 2 for digit in digits)
    channels = ", ".join(cpp_channel(int(digits[index:index + 2], 16)) for index in (0, 2, 4))
    lines.extend(["", f"inline constexpr Rgba kLiveEndedText{{{channels}, 1}};"])
    lines.extend(["", "}", "", "#endif", ""])
    return "\n".join(lines)
