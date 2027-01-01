import argparse
import pathlib
import sys

import error_defaults
import notice_defaults
import replay_defaults
import skip_defaults
import up_next_defaults
import volume_defaults
from token_cpp import render_cpp
from token_reference import render_reference
from token_languages import render_kotlin, render_swift, render_ts
from token_model import (
    COMMAND,
    CPP_PATH,
    CSS_PATH,
    DOCS_PATH,
    KOTLIN_PATH,
    MEDIA,
    REFERENCE_PATH,
    ROOT,
    SWIFT_PATH,
    TS_PATH,
    CssWriter,
    load,
    natural_key,
    number_text,
    oklch_text,
)


def hex_color(components):
    return "#" + "".join(f"{round(part * 255):02x}" for part in components)


def describe(kind, value, authored=None):
    if kind == "color":
        text = hex_color(value["srgb"])
        if authored is not None and authored["colorSpace"] == "oklch":
            text = f"{oklch_text(authored['components'])}, sRGB fallback {text}"
            if value["colorSpace"] != "srgb":
                parts = " ".join(number_text(part) for part in value["components"])
                text += f", Display P3 color({value['colorSpace']} {parts})"
        elif value["colorSpace"] != "srgb":
            parts = " ".join(number_text(part) for part in value["components"])
            text = f"color({value['colorSpace']} {parts}), sRGB fallback {text}"
        if value["alpha"] != 1:
            text += f" at {number_text(value['alpha'] * 100)}% alpha"
        return text
    if kind == "dimension":
        return f"{number_text(value)} px"
    if kind == "duration":
        return f"{number_text(value)} ms"
    if kind in {"number", "fontWeight"}:
        return number_text(value)
    if kind == "fontFamily":
        return ", ".join(value)
    if kind == "cubicBezier":
        return "cubic-bezier(" + ", ".join(number_text(part) for part in value) + ")"
    if kind == "shadow":
        return ", ".join(
            ("inset " if layer["inset"] else "")
            + " ".join(
                f"{number_text(layer[key])}px"
                for key in ("offsetX", "offsetY", "blur", "spread"))
            + " " + describe("color", layer["color"], source)
            for layer, source in zip(value, authored))
    return str(value)


def cell(text):
    return str(text).replace("|", "\\|").replace("\n", " ")


def render_docs(catalogue):
    lines = [
        "# Design token reference",
        "",
        f"Generated from [`themes/classic/tokens/`](../../themes/classic/tokens/) by `{COMMAND}`;",
        "do not edit it by hand. [Generated outputs](../../design/README.md#generated-outputs) explains the",
        "output files, the unit mapping and colour handling.",
        "",
        "## Contexts",
        "",
        "| Modifier | Contexts | Default | CSS attribute | Media query that selects a context |",
        "|----------|----------|---------|---------------|-------------------------------------|",
    ]
    for modifier in catalogue.modifiers:
        media = [
            f"`{query}` → `{context}`"
            for (name, context), query in MEDIA.items() if name == modifier.name
        ]
        lines.append(
            f"| `{modifier.name}` | {', '.join(f'`{context}`' for context in modifier.contexts)} "
            f"| `{modifier.default}` | `data-lux-{modifier.name}` | "
            f"{'; '.join(media) if media else 'none; set the attribute'} |")
    lines += [
        "",
        "## Tokens",
        "",
        "Default values are for the default context. Primitive tokens exist only as CSS custom properties, where",
        "aliases and contexts resolve them; renderers use semantic and component tokens.",
        "",
        "| Token | Tier | Type | CSS custom property | Identifier | Alias of | Varies with | Default | Description |",
        "|-------|------|------|---------------------|------------|----------|-------------|---------|-------------|",
    ]
    default = catalogue.default_index
    for token in sorted(catalogue.tokens, key=lambda item: natural_key(item.segments)):
        if not token.public:
            identifier, alias, varies = "CSS only", "", ""
        else:
            identifier = f"`{token.identifier}`"
            alias = f"`{token.alias}`" if token.alias else ""
            varies = (
                "alias" if token.alias
                else ", ".join(f"`{modifier.name}`" for modifier in token.modifiers) or "constant")
        lines.append(
            f"| `{token.name}` | {token.tier} | `{token.kind}` | `{token.css}` | {identifier} | "
            f"{alias} | {varies} | {cell(describe(token.kind, token.values[default], token.authored[default]))} | "
            f"{cell(token.description)} |")
    return "\n".join(lines) + "\n"


def render(catalogue, fixed_properties=None):
    css = CssWriter(catalogue).render(fixed_properties)
    defaults = (
        error_defaults.CSS_BASE + error_defaults.render_css() + notice_defaults.render_css()
        + skip_defaults.render_css() + volume_defaults.render_css())
    return {
        CSS_PATH: css.replace(error_defaults.CSS_BASE, defaults, 1),
        error_defaults.HEADER_PATH: error_defaults.render_header(),
        notice_defaults.HEADER_PATH: notice_defaults.render_header(),
        TS_PATH: render_ts(catalogue),
        SWIFT_PATH: render_swift(catalogue),
        KOTLIN_PATH: render_kotlin(catalogue),
        CPP_PATH: render_cpp(catalogue),
        DOCS_PATH: render_docs(catalogue),
        REFERENCE_PATH: render_reference(catalogue, COMMAND),
    }


def render_outputs(root):
    replay = replay_defaults.load(root)
    up_next = up_next_defaults.load(root)
    properties = replay_defaults.css_properties(replay)
    properties.update(up_next_defaults.css_properties(up_next))
    outputs = render(load(root / "themes/classic/tokens"), properties)
    outputs[replay_defaults.HEADER_PATH] = replay_defaults.render_header(replay)
    outputs[up_next_defaults.HEADER_PATH] = up_next_defaults.render_header(up_next)
    outputs[up_next_defaults.CARD_HEADER_PATH] = up_next_defaults.render_card_header(up_next)
    outputs[skip_defaults.HEADER_PATH] = skip_defaults.render_header()
    outputs[skip_defaults.WEB_PATH] = skip_defaults.render_web()
    outputs[volume_defaults.WEB_PATH] = volume_defaults.render_web()
    return outputs


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Generate CSS, TypeScript, Swift, Kotlin and C++ design-token outputs")
    parser.add_argument("--check", action="store_true",
                        help="fail when a committed output differs from the generated one")
    parser.add_argument("--root", type=pathlib.Path, default=ROOT)
    args = parser.parse_args(argv)
    root = args.root.resolve()
    try:
        outputs = render_outputs(root)
        stale = []
        for relative, content in outputs.items():
            path = root / relative
            if args.check:
                if not path.is_file() or path.read_bytes() != content.encode("utf-8"):
                    stale.append(relative)
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content.encode("utf-8"))
        if stale:
            raise ValueError(
                "stale generated token outputs: " + ", ".join(stale) + f"; run {COMMAND}")
    except (ValueError, OSError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
