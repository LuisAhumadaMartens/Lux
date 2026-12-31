from collections import namedtuple

CSS_BASE = ":root,\n:host {\n"
HEADER_PATH = "antumbra/desktop_ui/internal_include/lux/desktop_ui/error_style.h"

Metrics = namedtuple("Metrics", (
    "padding gap title_size advice_size icon_size code_size code_margin "
    "retry_size retry_margin retry_padding_x retry_padding_y"
))

SIZES = {
    "": Metrics(20, 8, 18, 13, 44, 11.5, 4, 12.5, 8, 11, 5),
    "compact-": Metrics(16, 5, 16, 12, 26, 11.5, 1, 12.5, 5, 11, 5),
    "short-": Metrics(16, 5, 14, 12, 0, 11.5, 1, 12.5, 5, 11, 5),
    "tiny-": Metrics(10, 3, 12, 12, 0, 10, 1, 11, 2, 10, 4),
}

LENGTHS = {
    "content-width": 460, "copy-inset-x": 14, "copy-inset-y": 12,
    "exit-size": 24, "exit-inset-x": 8, "exit-inset-y": 10, "exit-icon-size": 22,
    "exit-right": 20, "exit-bottom": 14,
    "sheet-padding-block": 22, "sheet-padding-inline": 30, "sheet-radius": 22, "sheet-blur": 22,
    "sheet-border-width": 1, "drawer-width": 304, "drawer-padding": 22, "drawer-radius": 22,
    "list-width": 380, "list-padding-block": 20, "list-padding-inline": 40,
    "list-portrait-padding-inline": 24, "list-title-size": 24, "list-advice-size": 14,
    "list-retry-size": 16, "list-short-retry-size": 14, "list-tiny-retry-size": 11.5,
    "list-retry-padding": 4,
}

NUMBERS = {"title-leading": 1.25, "advice-opacity": 0.8, "code-opacity": 0.62}
EM = {"list-title-tracking": -0.01}
CARD = {
    "enter-ms": 160, "arrive-ms": 220, "arrival-scale": 0.96, "list-arrival": 24,
    "list-scrim-strips": 96, "list-scrim-near-stop": 0.3, "list-scrim-middle-stop": 0.62,
}
COLOURS = {
    "text": (255, 255, 255, 1),
    "retry-text": (12, 16, 32, 1),
    "scrim": (5, 7, 16, 0.78),
    "compact-scrim": (5, 7, 16, 0.84),
    "sheet-scrim": (5, 7, 16, 0.3),
    "sheet-surface": (16, 18, 30, 0.7),
    "sheet-border": (255, 255, 255, 0.16),
    "drawer-scrim": (5, 7, 16, 0.5),
    "drawer-surface": (8, 10, 20, 0.95),
    "list-scrim-near": (4, 6, 14, 0.93),
    "list-scrim-middle": (4, 6, 14, 0.72),
    "list-scrim-far": (4, 6, 14, 0.4),
}


def render_css():
    properties = {name: f"{size}px" for name, size in LENGTHS.items()}
    properties.update({name: NUMBERS[name] for name in ("title-leading", "advice-opacity")})
    properties["advice-width"] = "36ch"
    properties.update({
        name: f"rgb({red} {green} {blue} / {alpha:.0%})"
        for name, (red, green, blue, alpha) in COLOURS.items()
    })
    properties.update({name: f"{value}em" for name, value in EM.items()})
    properties["code-text"] = f'rgb(255 255 255 / {NUMBERS["code-opacity"]:.0%})'
    properties["list-arrival"] = f"{CARD['list-arrival']}px"
    responsive_properties = {
        "": Metrics._fields,
        "compact-": ("padding", "gap", "title_size", "advice_size", "icon_size", "code_margin", "retry_margin"),
        "short-": ("title_size",),
        "tiny-": ("padding", "gap", "title_size", "code_size", "retry_size",
                  "retry_margin", "retry_padding_x", "retry_padding_y"),
    }
    for prefix, fields in responsive_properties.items():
        properties.update({
            prefix + name.replace("_", "-"): f"{getattr(SIZES[prefix], name)}px" for name in fields
        })
    properties.update({
        "compact-padding-block": "12px", "tiny-padding-block": "6px",
        "title-margin": "2px", "body-size": "14px", "retry-radius": "99px", "code-tracking": "0.02em",
        "touch-target": "44px", "touch-retry-padding": "11px 14px",
        "compact-exit-bottom": "10px", "compact-exit-right": "12px",
    })
    declarations = [f"  --lux-error-{name}: {value};" for name, value in properties.items()]
    return "\n".join([*declarations, ""])


def cpp_number(value):
    return f"{value}F" if isinstance(value, float) else str(value)


def cpp_name(name):
    return "kError" + "".join(word.title() for word in name.split("-"))


def cpp_channel(channel):
    return str(channel // 255) if channel in (0, 255) else f"{channel} / 255.0F"


def cpp_metrics(metrics, indent):
    fields = [f".{name} = {cpp_number(value)}" for name, value in metrics._asdict().items()]
    return indent + "return {" + (",\n" + indent + " " * len("return {")).join(fields) + "};"


def render_header():
    lines = [
        "#ifndef LUX_DESKTOP_UI_ERROR_STYLE_H_",
        "#define LUX_DESKTOP_UI_ERROR_STYLE_H_",
        "",
        '#include "lux/desktop_ui/geometry.h"',
        "",
        "namespace lux::desktop_ui {",
        "",
        "struct ErrorMetrics {",
        *(f"  float {name};" for name in Metrics._fields),
        "};",
        "",
    ]
    for name, size in {"compact-width": 480, **LENGTHS, "advice-columns": 36, **NUMBERS, **CARD}.items():
        lines.append(f"inline constexpr float {cpp_name(name)} = {cpp_number(size)};")
    lines.append("")
    for name, (red, green, blue, alpha) in COLOURS.items():
        identifier = "kCompactErrorScrim" if name == "compact-scrim" else cpp_name(name)
        prefix = f"inline constexpr Rgba {identifier}{{"
        channels = ", ".join(map(cpp_channel, (red, green, blue)))
        value = f"{prefix}{channels}, {cpp_number(alpha)}}};"
        if len(value) > 80:
            lines.extend([f"{prefix}{channels},", " " * len(prefix) + f"{cpp_number(alpha)}}};"])
        else:
            lines.append(value)
    lines.extend(["", "[[nodiscard]] inline ErrorMetrics DefaultErrorMetrics(float width) {"])
    for limit, prefix in ((240, "tiny-"), (340, "short-"), ("kErrorCompactWidth", "compact-")):
        lines.extend([f"  if (width < {limit}) {{", cpp_metrics(SIZES[prefix], "    "), "  }"])
    lines.extend([cpp_metrics(SIZES[""], "  "), "}", "", "}", "", "#endif", ""])
    return "\n".join(lines)
