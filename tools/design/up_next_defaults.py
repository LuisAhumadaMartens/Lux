import json

from error_defaults import cpp_channel, cpp_number

SOURCE_PATH = "ui/up_next.json"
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
        f'--lux-up-next-{name.replace("_", "-")}': f"{length}px"
        for name, length in values["lengths"].items()
    }
    properties.update({
        f'--lux-up-next-{name.replace("_", "-")}-colour': colour
        for name, colour in values["colours"].items()
    })
    return properties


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
