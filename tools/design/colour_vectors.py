import argparse
import contextlib
import json
import math
import pathlib
import sys
from unittest import mock

import color_gamut

ROOT = pathlib.Path(__file__).resolve().parents[2]
VECTORS = ROOT / "tools/design/fixtures/colour-vectors.json"
PALETTES = color_gamut.RGB_SPACES
EDGE_PALETTES = ("srgb", "display-p3")
LUMINANCE_WEIGHTS = (0.2126, 0.7152, 0.0722)
CONTRAST_TOLERANCE = 0.0006
BOUNDARY_TOLERANCE = 0.000075
INSIDE_OVERSHOOT = 0.00004
OUTSIDE_OVERSHOOT = 0.00012
EDGE_LIGHTNESS = 0.7
EDGE_HUE = 150


def oklch(lightness, chroma, hue):
    return {"colorSpace": "oklch", "components": [lightness, chroma, hue]}


def display_p3(*components):
    return {"colorSpace": "display-p3", "components": list(components)}


def srgb(*components, alpha=None):
    colour = {"colorSpace": "srgb", "components": list(components)}
    if alpha is not None:
        colour["alpha"] = alpha
    return colour


def power_decode(value):
    return math.copysign(abs(value) ** 2.4, value)


def power_encode(value):
    return math.copysign(abs(value) ** (1 / 2.4), value)


@contextlib.contextmanager
def contract_transfer():
    with mock.patch.object(color_gamut, "rec2020_decode", power_decode), \
            mock.patch.object(color_gamut, "rec2020_encode", power_encode):
        yield


def map_colour(colour, palette):
    xyz = color_gamut.to_xyz(colour["colorSpace"], [float(part) for part in colour["components"]])
    return list(color_gamut.rounded(color_gamut.gamut_map(xyz, palette)))


def map_all(colour):
    with contract_transfer():
        return {palette: map_colour(colour, palette) for palette in PALETTES}


def relative_luminance(rgb):
    return sum(weight * color_gamut.srgb_decode(part)
               for weight, part in zip(LUMINANCE_WEIGHTS, rgb))


def displayed_luminance(colour, palette):
    mapped = map_colour(colour, palette)
    xyz = color_gamut.to_xyz(palette, mapped)
    return relative_luminance(color_gamut.xyz_to_rgb(xyz, "srgb"))


def contrast(foreground, background):
    ratios = {}
    with contract_transfer():
        for palette in PALETTES:
            first = displayed_luminance(foreground, palette)
            second = displayed_luminance(background, palette)
            ratios[palette] = round((max(first, second) + 0.05) / (min(first, second) + 0.05), 4)
    return ratios


def edge_chroma(palette, overshoot):
    low, high = 0.0, 1.0
    with contract_transfer():
        for _ in range(100):
            middle = (low + high) / 2
            xyz = color_gamut.oklch_to_xyz(EDGE_LIGHTNESS, middle, math.radians(EDGE_HUE))
            if min(color_gamut.xyz_to_rgb(xyz, palette)) >= -overshoot:
                low = middle
            else:
                high = middle
    return round(low, 8)


def colour_cases():
    cases = [
        ("oklch cyan beyond Display P3", oklch(0.76, 0.27, 220)),
        ("oklch green beyond Rec. 2020", oklch(0.7, 0.4, 150)),
        ("oklch teal inside sRGB", oklch(0.5, 0.1, 200)),
        ("oklch pink at high lightness", oklch(0.9, 0.3, 30)),
        ("oklch violet at low lightness", oklch(0.3, 0.35, 300)),
        ("oklch orange", oklch(0.6, 0.15, 45)),
        ("oklch grey blue", oklch(0.55, 0.02, 260)),
        ("oklch pale yellow", oklch(0.95, 0.05, 100)),
        ("oklch dark red", oklch(0.35, 0.3, 20)),
        ("oklch black endpoint with chroma", oklch(0, 0.3, 100)),
        ("oklch white endpoint with chroma", oklch(1, 0.3, 100)),
        ("Display P3 red", display_p3(1, 0, 0)),
        ("Display P3 green", display_p3(0.2, 0.8, 0.4)),
        ("sRGB blue", srgb(0.28235, 0.5, 0.9)),
        ("sRGB translucent", srgb(0.25, 0.5, 0.75, alpha=0.4)),
    ]
    for palette in EDGE_PALETTES:
        for label, overshoot in (("inside", INSIDE_OVERSHOOT), ("outside", OUTSIDE_OVERSHOOT)):
            chroma = edge_chroma(palette, overshoot)
            cases.append((
                f"{palette} gamut edge {label} the {BOUNDARY_TOLERANCE} tolerance",
                oklch(EDGE_LIGHTNESS, chroma, EDGE_HUE)))
    return cases


def rounding_cases():
    return [
        [0.015625, 0.046875, 0.078125],
        [0.109375, 0.140625, 0.171875],
        [0.203125, 0.234375, 0.265625],
        [0.5, 0.25, 0.125],
    ]


def contrast_cases():
    return [
        ("ADR-0069 override over opaque 484848",
         oklch(0.76, 0.27, 220), srgb(0.28235, 0.28235, 0.28235)),
        ("white on black", srgb(1, 1, 1), srgb(0, 0, 0)),
        ("grey 767676 on white", srgb(0.4627451, 0.4627451, 0.4627451), srgb(1, 1, 1)),
        ("Display P3 red on black", display_p3(1, 0, 0), srgb(0, 0, 0)),
        ("dark teal on pale yellow", oklch(0.4, 0.08, 200), oklch(0.95, 0.05, 100)),
    ]


def build():
    return {
        "colours": [
            {"name": name, "colour": colour, "palettes": map_all(colour)}
            for name, colour in colour_cases()
        ],
        "rounding": [
            {"input": values, "output": [round(part, color_gamut.PRECISION) + 0.0 for part in values]}
            for values in rounding_cases()
        ],
        "contrast": [
            {"name": name, "foreground": foreground, "background": background,
             "srgb_preview": {"foreground": map_all(foreground)["srgb"],
                              "background": map_all(background)["srgb"]},
             "ratios": contrast(foreground, background), "tolerance": CONTRAST_TOLERANCE}
            for name, foreground, background in contrast_cases()
        ],
    }


def render():
    return json.dumps(build(), indent=2) + "\n"


def main(arguments):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    options = parser.parse_args(arguments)
    text = render()
    if options.check:
        if VECTORS.read_text(encoding="utf-8") != text:
            print(f"{VECTORS} is out of date: run tools/design/colour_vectors.py", file=sys.stderr)
            return 1
        return 0
    VECTORS.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
