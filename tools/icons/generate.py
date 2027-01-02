import argparse
from fractions import Fraction
import json
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = pathlib.Path('design/icons/icons.json')
DESKTOP = pathlib.Path('antumbra/desktop_ui/generated')
HEADERS = pathlib.Path('antumbra/desktop_ui/internal_include/lux/desktop_ui/generated')
WEB = pathlib.Path('web/generated/icons')
WEBSITE = pathlib.Path('tools/site/public/generated/icons')
ANDROID = pathlib.Path('antumbra/generated/android/res')
APPLE = pathlib.Path('antumbra/generated/apple/LuxIcons.xcassets')
GRID = 24
MAX_ICONS = 64
NAME = re.compile(r'[a-z][a-z0-9_]*\Z')
IDENTIFIER = re.compile(r'[A-Z][A-Za-z0-9]*\Z')
NUMBER = r'[0-9]+(?:\.[0-9]+)?'
PATH_DATA = re.compile(r'M[0-9MAvlzZ .\-]+\Z')
COMMAND = re.compile(rf'(?:M {NUMBER} {NUMBER}|L {NUMBER} {NUMBER}|C(?: {NUMBER}){{6}}|Z)(?: |\Z)')


def load_catalogue(root):
    icons = json.loads((root / SOURCE).read_text())['icons']
    tokens = set()
    ids = set()
    if not icons or len(icons) > MAX_ICONS:
        raise ValueError('icon count exceeds capacity')
    for icon in icons:
        if set(icon) - {'name', 'id', 'path', 'aliases', 'svg', 'legacyPath', 'legacyFallback'}:
            raise ValueError('unknown icon fields')
        if 'legacyFallback' in icon and icon['legacyFallback'] is not True:
            raise ValueError('legacyFallback must be true when present')
        if not NAME.fullmatch(icon['name']) or not IDENTIFIER.fullmatch(icon['id']):
            raise ValueError('invalid icon name or identifier')
        if icon['id'] in ids:
            raise ValueError('duplicate icon identifier')
        ids.add(icon['id'])
        for name in [icon['name'], *icon.get('aliases', [])]:
            if not NAME.fullmatch(name) or name in tokens:
                raise ValueError('invalid or duplicate token')
            tokens.add(name)
        if 'svg' in icon:
            if 'path' in icon or 'aliases' in icon:
                raise ValueError('a theme glyph has one drawing and no aliases')
            try:
                element = ET.fromstring(icon['svg'])
            except ET.ParseError as error:
                raise ValueError('invalid SVG glyph') from error
            if element.tag != 'path' or 'd' not in element.attrib or len(element):
                raise ValueError('a theme glyph must be one SVG path')
            if 'legacyPath' in icon:
                contours(icon['legacyPath'])
        else:
            if 'legacyPath' in icon:
                raise ValueError('a legacy path is only needed when a glyph changes')
            contours(icon['path'])
    if 'Dot' not in ids:
        raise ValueError('missing fallback icon')
    return icons


def load(root):
    return [icon for icon in load_catalogue(root) if 'path' in icon]


def load_web_only(root):
    document = json.loads((root / SOURCE).read_text())
    icons = document.get('web_only', [])
    taken = {name for icon in document['icons'] for name in [icon['name'], *icon.get('aliases', [])]}
    for icon in icons:
        if set(icon) != {'name', 'path'}:
            raise ValueError('unknown web icon fields')
        if not NAME.fullmatch(icon['name']) or icon['name'] in taken:
            raise ValueError('invalid or duplicate token')
        taken.add(icon['name'])
        contours(icon['path'])
    return icons


def load_strokes(root):
    strokes = json.loads((root / SOURCE).read_text()).get('strokes', [])
    names = set()
    for stroke in strokes:
        if set(stroke) != {'name', 'arc', 'tip'}:
            raise ValueError('unknown stroked drawing fields')
        if not NAME.fullmatch(stroke['name']) or stroke['name'] in names:
            raise ValueError('invalid or duplicate stroked drawing')
        if not all(PATH_DATA.fullmatch(stroke[part]) for part in ('arc', 'tip')):
            raise ValueError('invalid stroked drawing')
        names.add(stroke['name'])
    return strokes


def path_element(data):
    return f'R"(<path d="{data}")"'


def stroke_outputs(strokes):
    constants = ''.join(
        f'inline constexpr StrokedDrawing k{"".join(word.capitalize() for word in stroke["name"].split("_"))}{{\n'
        f'    .arc = {path_element(stroke["arc"])},\n    .tip = {path_element(stroke["tip"])},\n'
        f'    .outline = {path_element(stroke["arc"] + stroke["tip"])}}};\n'
        for stroke in strokes
    )
    header = ('#ifndef LUX_DESKTOP_UI_GENERATED_STROKED_DRAWINGS_H_\n#define LUX_DESKTOP_UI_GENERATED_STROKED_DRAWINGS_H_\n\n'
              '#include <string_view>\n\nnamespace lux::desktop_ui {\n\nstruct StrokedDrawing {\n  std::string_view arc;\n'
              '  std::string_view tip;\n  std::string_view outline;\n};\n\n' + constants + '\n}\n\n#endif\n')
    values = {stroke['name']: {'arc': stroke['arc'], 'tip': stroke['tip']} for stroke in strokes}
    module = f'export const STROKES = {json.dumps(values, indent=2)};\n'
    return {HEADERS / 'stroked_drawings.h': header.encode(), WEB / 'strokes.mjs': module.encode()}


def website_outputs(root):
    website = json.loads((root / SOURCE).read_text()).get('website', {})
    if not website:
        return {}
    inline = website['inline']
    images = website['images']
    for drawings, tag in ((inline, 'svg'), (images, '{http://www.w3.org/2000/svg}svg')):
        for name, svg in drawings.items():
            try:
                element = ET.fromstring(svg)
            except ET.ParseError as error:
                raise ValueError(f'invalid website SVG: {name}') from error
            if not NAME.fullmatch(name) or element.tag != tag or 'viewBox' not in element.attrib or not len(element):
                raise ValueError(f'invalid website icon: {name}')
    module = f'export const WEBSITE_ICONS = {json.dumps(inline, indent=2)};\n'
    files = {WEBSITE / 'icons.mjs': module.encode()}
    files.update({WEBSITE / f'{name}.svg': (svg + '\n').encode() for name, svg in images.items()})
    return files


def orientation(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def on_segment(a, b, p):
    return (orientation(a, b, p) == 0
            and min(a[0], b[0]) <= p[0] <= max(a[0], b[0])
            and min(a[1], b[1]) <= p[1] <= max(a[1], b[1]))


def intersects(a, b, c, d):
    ab_c, ab_d = orientation(a, b, c), orientation(a, b, d)
    cd_a, cd_b = orientation(c, d, a), orientation(c, d, b)
    return ((ab_c * ab_d < 0 and cd_a * cd_b < 0)
            or on_segment(a, b, c) or on_segment(a, b, d)
            or on_segment(c, d, a) or on_segment(c, d, b))


def validate_simple(points):
    count = len(points)
    for i, a in enumerate(points):
        b = points[(i + 1) % count]
        c = points[(i + 2) % count]
        if a == b or (orientation(a, b, c) == 0
                      and (a[0] - b[0]) * (c[0] - b[0]) + (a[1] - b[1]) * (c[1] - b[1]) > 0):
            raise ValueError('polygon has a repeated or overlapping edge')
        for j in range(i + 1, count):
            if j == i + 1 or (i == 0 and j == count - 1):
                continue
            if intersects(a, b, points[j], points[(j + 1) % count]):
                raise ValueError('polygon self-intersects')


def tokenise(path):
    commands = []
    position = 0
    while position < len(path):
        match = COMMAND.match(path, position)
        if match is None:
            raise ValueError('only absolute M, L, C and Z commands are supported')
        parts = match.group().split()
        commands.append((parts[0], [Fraction(value) for value in parts[1:]]))
        position = match.end()
    return commands


def area_of(points):
    return sum(points[i][0] * points[(i + 1) % len(points)][1] - points[(i + 1) % len(points)][0] * points[i][1] for i in range(len(points)))


def contours(path):
    result = []
    winding = None
    current = None
    for op, values in tokenise(path):
        if op == 'M':
            if current is not None:
                raise ValueError('subpath is not closed')
            current = {'points': [(values[0], values[1])], 'curved': False}
            continue
        if current is None:
            raise ValueError('path must start a subpath with M')
        if op == 'Z':
            result.append(current)
            current = None
            continue
        if op == 'C':
            current['curved'] = True
            for index in range(0, 6, 2):
                if not (0 <= values[index] <= GRID and 0 <= values[index + 1] <= GRID):
                    raise ValueError('point outside viewBox')
        current['points'].append((values[-2], values[-1]))
    if current is not None or not result:
        raise ValueError('subpath is not closed')
    for contour in result:
        points = contour['points']
        if any(not (0 <= x <= GRID and 0 <= y <= GRID) for x, y in points):
            raise ValueError('point outside viewBox')
        if len(set(points)) < (2 if contour['curved'] else 3):
            raise ValueError('degenerate subpath')
        if contour['curved']:
            continue
        validate_simple(points)
        area = area_of(points)
        if area == 0:
            raise ValueError('degenerate polygon')
        if winding is not None and (area > 0) != winding:
            raise ValueError('polygon winding must agree')
        winding = area > 0
    return result


def outputs(icons, web_only=(), theme_glyphs=()):
    files = {}
    desktop = [*icons, *theme_glyphs]
    entries = ',\n'.join('  k' + icon['id'] for icon in desktop)
    files[HEADERS / 'icon_ids.h'] = ('#ifndef LUX_DESKTOP_UI_GENERATED_ICON_IDS_H_\n#define LUX_DESKTOP_UI_GENERATED_ICON_IDS_H_\n\n#include <cstddef>\n#include <cstdint>\n\nnamespace lux::desktop_ui {\n\nenum class IconId : std::uint8_t {\n' + entries + '\n};\n\ninline constexpr std::size_t kIconCount = ' + str(len(desktop)) + ';\n\n}\n\n#endif\n').encode()
    pairs = [(name, icon['id']) for icon in desktop for name in [icon['name'], *icon.get('aliases', [])]]
    files[DESKTOP / 'icon_tokens.inc'] = (''.join('    {.token = "icon.' + name + '", .icon = IconId::k' + ident + '},\n' for name, ident in pairs)).encode()
    files[DESKTOP / 'icon_names.inc'] = (''.join(
        f'    {{.icon = IconId::k{icon["id"]}, .name = "{icon["name"]}", '
        f'.has_legacy_fallback = {str("svg" in icon or "legacyFallback" in icon).lower()}}},\n'
        for icon in desktop
    )).encode()
    files[APPLE / 'Contents.json'] = b'{"info":{"author":"xcode","version":1}}\n'
    sheet = []
    for index, icon in enumerate(icons):
        name, path = icon['name'], icon['path']
        svg = f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="{path}"/></svg>\n'
        android = f'<vector xmlns:android="http://schemas.android.com/apk/res/android" android:width="24dp" android:height="24dp" android:viewportWidth="24" android:viewportHeight="24"><path android:fillColor="#FF000000" android:pathData="{path}"/></vector>\n'
        files[WEB / (name + '.svg')] = svg.encode()
        files[ANDROID / 'drawable' / ('icon_' + name + '.xml')] = android.encode()
        asset = APPLE / ('icon_' + name + '.imageset')
        files[asset / (name + '.svg')] = svg.encode()
        files[asset / 'Contents.json'] = (json.dumps({'images': [{'filename': name + '.svg', 'idiom': 'universal'}], 'info': {'author': 'xcode', 'version': 1}, 'properties': {'preserves-vector-representation': True, 'template-rendering-intent': 'template'}}, separators=(',', ':')) + '\n').encode()
        sheet.append(f'<g transform="translate({(index % 6) * 100} {(index // 6) * 70})"><path transform="translate(38 2)" d="{path}"/><text x="50" y="46" text-anchor="middle" font-size="8">{name}</text></g>')
    files[WEB / 'sheet.svg'] = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 600 ' + str(((len(icons) + 5) // 6) * 70) + '">' + ''.join(sheet) + '</svg>\n').encode()
    web_tokens = {f'icon.{name}': f'{icon["name"]}.svg' for icon in icons for name in [icon['name'], *icon.get('aliases', [])]}
    for icon in theme_glyphs:
        file = icon['name'] + '.svg'
        drawing = f'<path d="{icon["legacyPath"]}"/>' if 'legacyPath' in icon else icon['svg']
        files[WEB / file] = f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">{drawing}</svg>\n'.encode()
        web_tokens['icon.' + icon['name']] = file
    for icon in web_only:
        files[WEB / (icon['name'] + '.svg')] = f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="{icon["path"]}"/></svg>\n'.encode()
        web_tokens['icon.' + icon['name']] = icon['name'] + '.svg'
    files[WEB / 'tokens.json'] = (json.dumps(web_tokens, indent=2) + '\n').encode()
    platform_tokens = (json.dumps({f'icon.{name}': f'icon_{icon["name"]}' for icon in icons for name in [icon['name'], *icon.get('aliases', [])]}, indent=2) + '\n').encode()
    android_lookup = [(name, icon['name']) for icon in icons for name in [icon['name'], *icon.get('aliases', [])]]
    names = ''.join(f'    <item>icon.{name}</item>\n' for name, _ in android_lookup)
    drawables = ''.join(f'    <item>@drawable/icon_{name}</item>\n' for _, name in android_lookup)
    files[ANDROID / 'values' / 'lux_icon_tokens.xml'] = (
        '<resources>\n  <string-array name="lux_icon_tokens" translatable="false">\n'
        + names + '  </string-array>\n  <array name="lux_icon_drawables">\n'
        + drawables + '  </array>\n</resources>\n'
    ).encode()
    files[ANDROID.parent / 'icon_tokens.json'] = platform_tokens
    files[APPLE.parent / 'icon_tokens.json'] = platform_tokens
    return files


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args(argv)
    try:
        catalogue = load_catalogue(ROOT)
        files = outputs(
            [icon for icon in catalogue if 'path' in icon],
            load_web_only(ROOT),
            [icon for icon in catalogue if 'svg' in icon],
        )
        files.update(stroke_outputs(load_strokes(ROOT)))
        files.update(website_outputs(ROOT))
    except (ValueError, KeyError, TypeError) as error:
        print(error, file=sys.stderr)
        return 1
    stale = []
    for directory in (DESKTOP, HEADERS, WEB, WEBSITE, ANDROID, APPLE):
        base = ROOT / directory
        if base.exists():
            stale.extend(path for path in base.rglob('*') if path.is_file() and path.relative_to(ROOT) not in files)
    if stale:
        for path in stale:
            print(f'unexpected generated file: {path.relative_to(ROOT)}', file=sys.stderr)
        return 1
    for name, contents in files.items():
        path = ROOT / name
        if args.check:
            if not path.is_file() or path.read_bytes() != contents:
                print(f'out of date: {name}', file=sys.stderr)
                return 1
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(contents)
    return 0


if __name__ == '__main__':
    sys.exit(main())
