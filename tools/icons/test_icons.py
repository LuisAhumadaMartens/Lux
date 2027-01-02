import contextlib
import hashlib
import io
import json
import os
import pathlib
import re
import struct
import subprocess
import tempfile
import unittest
from unittest import mock
import xml.etree.ElementTree as ET
import zlib

import check_literals
import generate

ROOT = generate.ROOT


def inside(polygon, x, y):
    crossings = 0
    for a, b in zip(polygon, polygon[1:] + polygon[:1]):
        if (a[1] > y) != (b[1] > y):
            if x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0]:
                crossings += 1
    return crossings % 2 == 1


def edge_distance(polygon, x, y):
    nearest = float('inf')
    for a, b in zip(polygon, polygon[1:] + polygon[:1]):
        dx, dy = b[0] - a[0], b[1] - a[1]
        length = dx * dx + dy * dy
        t = max(0, min(1, ((x - a[0]) * dx + (y - a[1]) * dy) / length)) if length else 0
        nearest = min(nearest, ((x - a[0] - t * dx) ** 2 + (y - a[1] - t * dy) ** 2) ** 0.5)
    return nearest


def flatten(path, steps=64):
    shapes = []
    for op, values in generate.tokenise(path):
        numbers = [float(value) for value in values]
        if op == 'M':
            shapes.append([(numbers[0], numbers[1])])
        elif op == 'L':
            shapes[-1].append((numbers[0], numbers[1]))
        elif op == 'C':
            start = shapes[-1][-1]
            controls = [start, *zip(numbers[0::2], numbers[1::2])]
            for step in range(1, steps + 1):
                t = step / steps
                weights = ((1 - t) ** 3, 3 * (1 - t) ** 2 * t, 3 * (1 - t) * t ** 2, t ** 3)
                shapes[-1].append(tuple(sum(weight * point[axis] for weight, point in zip(weights, controls)) for axis in (0, 1)))
    return shapes


class IconGoldenTest(unittest.TestCase):
    def test_asset_paths_and_tokens(self):
        icons = generate.load(ROOT)
        web = json.loads((ROOT / generate.WEB / 'tokens.json').read_text())
        android = json.loads((ROOT / generate.ANDROID.parent / 'icon_tokens.json').read_text())
        apple = json.loads((ROOT / generate.APPLE.parent / 'icon_tokens.json').read_text())
        web_only = generate.load_web_only(ROOT)
        theme_glyphs = [icon for icon in generate.load_catalogue(ROOT) if 'svg' in icon]
        self.assertEqual(len(web), sum(1 + len(icon.get('aliases', [])) for icon in icons)
                         + len(web_only) + len(theme_glyphs))
        for icon in web_only:
            svg = ET.parse(ROOT / generate.WEB / (icon['name'] + '.svg')).getroot()
            self.assertEqual(svg[0].attrib['d'], icon['path'])
            self.assertEqual(web['icon.' + icon['name']], icon['name'] + '.svg')
        for icon in theme_glyphs:
            name = icon['name']
            svg = ET.parse(ROOT / generate.WEB / (name + '.svg')).getroot()
            expected = {'d': icon['legacyPath']} if 'legacyPath' in icon else ET.fromstring(icon['svg']).attrib
            self.assertEqual(svg[0].attrib, expected)
            self.assertEqual(web['icon.' + name], name + '.svg')
        for icon in icons:
            name = icon['name']
            svg = ET.parse(ROOT / generate.WEB / (name + '.svg')).getroot()
            vector = ET.parse(ROOT / generate.ANDROID / 'drawable' / ('icon_' + name + '.xml')).getroot()
            asset = ROOT / generate.APPLE / ('icon_' + name + '.imageset')
            apple_svg = ET.parse(asset / (name + '.svg')).getroot()
            paths = [svg[0].attrib['d'], vector[0].attrib['{http://schemas.android.com/apk/res/android}pathData'], apple_svg[0].attrib['d']]
            self.assertEqual(paths, [icon['path']] * 3, name)
            for token in [name, *icon.get('aliases', [])]:
                self.assertEqual(web['icon.' + token], name + '.svg')
                self.assertEqual(android['icon.' + token], 'icon_' + name)
                self.assertEqual(apple['icon.' + token], 'icon_' + name)

    def test_stroked_drawings_reach_both_players(self):
        strokes = generate.load_strokes(ROOT)
        module = (ROOT / generate.WEB / 'strokes.mjs').read_text()
        header = (ROOT / generate.HEADERS / 'stroked_drawings.h').read_text()
        for stroke in strokes:
            for part in (stroke['arc'], stroke['tip']):
                self.assertIn(f'"{part}"', module)
                self.assertIn(f'<path d="{part}"', header)
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / generate.SOURCE).parent.mkdir(parents=True)
            (root / generate.SOURCE).write_text(json.dumps({'strokes': [{'name': 'ring', 'arc': 'M1 1"', 'tip': 'M1 1z'}]}))
            with self.assertRaisesRegex(ValueError, 'invalid stroked drawing'):
                generate.load_strokes(root)

    def test_website_icons_are_generated_from_the_catalogue(self):
        website = json.loads((ROOT / generate.SOURCE).read_text())['website']
        module = (ROOT / generate.WEBSITE / 'icons.mjs').read_text()
        prefix = 'export const WEBSITE_ICONS = '
        self.assertTrue(module.startswith(prefix))
        self.assertEqual(json.loads(module[len(prefix):].removesuffix(';\n')), website['inline'])
        for name, svg in website['images'].items():
            self.assertEqual((ROOT / generate.WEBSITE / f'{name}.svg').read_text(), svg + '\n')

    def test_android_resource_arrays_resolve_every_token(self):
        root = ROOT / generate.ANDROID
        values = ET.parse(root / 'values' / 'lux_icon_tokens.xml')
        tokens = [item.text for item in values.findall("./string-array[@name='lux_icon_tokens']/item")]
        references = [item.text for item in values.findall("./array[@name='lux_icon_drawables']/item")]
        expected = [(f'icon.{name}', f'@drawable/icon_{icon["name"]}') for icon in generate.load(ROOT)
                    for name in [icon['name'], *icon.get('aliases', [])]]
        self.assertCountEqual(list(zip(tokens, references, strict=True)), expected)

    def test_android_resources_compile_and_link(self):
        aapt2 = os.environ.get('LUX_ANDROID_AAPT2')
        android_jar = os.environ.get('LUX_ANDROID_JAR')
        if not aapt2 and not android_jar:
            self.skipTest('set LUX_ANDROID_AAPT2 and LUX_ANDROID_JAR to check Android resources')
        self.assertTrue(aapt2 and android_jar, 'both Android tool paths are required')
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            compiled = root / 'compiled'
            compiled.mkdir()
            manifest = root / 'AndroidManifest.xml'
            manifest.write_text(
                '<manifest xmlns:android="http://schemas.android.com/apk/res/android" '
                'package="cat.lux.icons.test"><uses-sdk android:minSdkVersion="28"/>'
                '<application/></manifest>\n'
            )
            apk = root / 'icons.apk'
            subprocess.run([aapt2, 'compile', '--dir', str(ROOT / generate.ANDROID), '-o', str(compiled)], check=True)
            flat_files = sorted(compiled.glob('*.flat'))
            self.assertTrue(flat_files)
            subprocess.run(
                [aapt2, 'link', '-I', android_jar, '--manifest', str(manifest), '-o', str(apk),
                 *(str(path) for path in flat_files)],
                check=True,
            )
            table = subprocess.check_output([aapt2, 'dump', 'resources', str(apk)], text=True)
            icons = generate.load(ROOT)
            for icon in icons:
                self.assertRegex(table, rf'\bdrawable/icon_{re.escape(icon["name"])}(?=\s|$)')
                xml = subprocess.check_output(
                    [aapt2, 'dump', 'xmltree', str(apk), '--file',
                     f'res/drawable/icon_{icon["name"]}.xml'],
                    text=True,
                )
                match = re.search(r':pathData\(0x[0-9a-fA-F]+\)="([^"]*)"', xml)
                self.assertIsNotNone(match, f'missing compiled path for {icon["name"]}')
                self.assertEqual(match.group(1), icon['path'])
            arrays = {}
            for name in ('lux_icon_tokens', 'lux_icon_drawables'):
                match = re.search(
                    rf'(?ms)^\s*resource \S+ array/{name}\s*\n'
                    r'\s*\(\) \(array\) size=(\d+)\s*\n\s*\[(.*?)\]',
                    table,
                )
                self.assertIsNotNone(match, f'missing compiled array {name}')
                entries = [entry.strip().strip('"') for entry in match.group(2).split(',')]
                self.assertEqual(len(entries), int(match.group(1)))
                arrays[name] = entries
            expected = [(f'icon.{name}', f'@drawable/icon_{icon["name"]}') for icon in icons
                        for name in [icon['name'], *icon.get('aliases', [])]]
            self.assertCountEqual(
                list(zip(arrays['lux_icon_tokens'], arrays['lux_icon_drawables'], strict=True)), expected
            )

    def test_golden_sheet(self):
        self.assertEqual(hashlib.sha256((ROOT / generate.WEB / 'sheet.svg').read_bytes()).hexdigest(), 'a0fc19e242280f3c34c3dcb59eb1bfed8a8fbb7b671d3a3ec0fcf8cf78d8d0ae')

    def test_visual_sheet(self):
        image = (ROOT / 'tools/icons/golden/icon_sheet.png').read_bytes()
        self.assertEqual(image[:8], b'\x89PNG\r\n\x1a\n')
        offset = 8
        compressed = b''
        width = height = 0
        while offset < len(image):
            length = struct.unpack_from('>I', image, offset)[0]
            kind = image[offset + 4:offset + 8]
            payload = image[offset + 8:offset + 8 + length]
            if kind == b'IHDR':
                width, height, depth, colour, compression, filtering, interlace = struct.unpack('>IIBBBBB', payload)
                self.assertEqual((depth, colour, compression, filtering, interlace), (8, 0, 0, 0, 0))
            if kind == b'IDAT':
                compressed += payload
            offset += length + 12
        icons = generate.load(ROOT)
        self.assertEqual((width, height), (6 * 48, ((len(icons) + 5) // 6) * 48))
        pixels = zlib.decompress(compressed)
        shapes = [flatten(icon['path']) for icon in icons]
        for y in range(height):
            self.assertEqual(pixels[y * (width + 1)], 0)
            for x in range(width):
                index = y // 48 * 6 + x // 48
                expected = 255
                if index < len(icons):
                    px, py = (x % 48 + 0.5) / 2, (y % 48 + 0.5) / 2
                    if any(edge_distance(shape, px, py) < 0.05 for shape in shapes[index]):
                        continue
                    covered = any(inside(shape, px, py) for shape in shapes[index])
                    expected = 0 if covered else 255
                self.assertEqual(pixels[y * (width + 1) + x + 1], expected, (x, y))

    def test_web_only_icons_cannot_take_a_shared_token(self):
        square = 'M 0 0 L 4 0 L 4 4 L 0 4 Z'
        shared = [{'name': 'dot', 'id': 'Dot', 'path': square, 'aliases': ['point']}]
        for entry in (
            {'name': 'dot', 'path': square},
            {'name': 'point', 'path': square},
            {'name': 'Bars', 'path': square},
            {'name': 'bars', 'path': square, 'id': 'Bars'},
            {'name': 'bars', 'path': 'M 0 0 L 4 0'},
        ):
            with self.subTest(entry=entry), tempfile.TemporaryDirectory() as directory:
                root = pathlib.Path(directory)
                (root / generate.SOURCE).parent.mkdir(parents=True)
                (root / generate.SOURCE).write_text(json.dumps({'icons': shared, 'web_only': [entry]}))
                with self.assertRaises(ValueError):
                    generate.load_web_only(root)

    def test_invalid_paths_are_rejected(self):
        for path in (
            'M 0 0 L 1 1 L 25 0 Z',
            'M 0 0 L 1 1 L 2 2 Z',
            'M 0 0 L 1 1 Z',
            'M 0 0 L 2 0 L 0 2 Z M 0 0 L 0 2 L 2 0 Z',
            'M 0 0 C 1 1 2 2 25 3 Z',
            'M 0 0 C 1 1 2 2 0 0 Z',
            'M 0 0 C 1 1 2 2 3 Z',
            'M 0 0 Q 1 1 2 2 Z',
            'M 0 0 L 4 0 L 4 4',
            'L 4 0 L 4 4 Z',
            'm 0 0 l 4 0 l 4 4 z',
            'M 0 0 L 4 0 M 1 1 L 4 4 Z',
        ):
            with self.subTest(path=path), self.assertRaises(ValueError):
                generate.contours(path)

    def test_self_intersecting_polygons_are_rejected(self):
        for path in (
            'M 12 1 L 18 21 L 2 8 L 22 8 L 6 21 Z',
            'M 0 0 L 4 4 L 0 4 L 3 0 Z',
            'M 0 0 L 4 0 L 4 4 L 2 0 L 0 4 Z',
            'M 0 0 L 4 0 L 2 0 L 4 4 L 0 4 Z',
            'M 0 0 L 4 0 L 4 0 L 4 4 L 0 4 Z',
            'M 0 0 L 24 0 L 24 24 L 0 24 Z M 12 1 L 18 21 L 2 8 L 22 8 L 6 21 Z',
        ):
            with self.subTest(path=path), self.assertRaises(ValueError):
                generate.contours(path)

    def test_simple_concave_and_collinear_polygons_are_allowed(self):
        for path in (
            'M 0 0 L 4 0 L 4 4 L 2 2 L 0 4 Z',
            'M 0 0 L 2 0 L 4 0 L 4 4 L 0 4 Z',
            'M 0 0 L 2.0000000000000001 0 L 4 0 L 4 4 L 0 4 Z',
        ):
            with self.subTest(path=path):
                self.assertEqual(len(generate.contours(path)), 1)

    def test_curved_subpaths_are_allowed(self):
        for path, count in (
            ('M 12 2 C 18 2 22 6 22 12 C 22 18 18 22 12 22 C 6 22 2 18 2 12 C 2 6 6 2 12 2 Z', 1),
            ('M 2 12 C 6 2 18 2 22 12 C 18 22 6 22 2 12 Z', 1),
            ('M 0 0 L 24 0 L 24 24 L 0 24 Z M 12 4 C 16 4 20 8 20 12 C 20 16 16 20 12 20 C 8 20 4 16 4 12 C 4 8 8 4 12 4 Z', 2),
        ):
            with self.subTest(path=path):
                self.assertEqual(len(generate.contours(path)), count)

    def test_flattened_curves_bulge_past_their_end_points(self):
        shape = flatten('M 2 12 C 6 2 18 2 22 12 C 18 22 6 22 2 12 Z')[0]
        self.assertTrue(inside(shape, 12.25, 12.25))
        self.assertTrue(inside(shape, 12.25, 5.25))
        self.assertFalse(inside(shape, 12.25, 3.25))

    def test_curves_stay_inside_the_view_box(self):
        with self.assertRaises(ValueError):
            generate.contours('M 2 12 C 6 -2 18 2 22 12 C 18 22 6 22 2 12 Z')

    def test_nested_same_winding_subpaths_are_allowed(self):
        path = 'M 0 0 L 24 0 L 24 24 L 0 24 Z M 4 4 L 20 4 L 20 20 L 4 20 Z'
        self.assertEqual(len(generate.contours(path)), 2)

    def test_check_detects_stale_output(self):
        original = pathlib.Path.read_bytes

        def altered(path):
            data = original(path)
            return b'changed' if path.name == 'icon_names.inc' else data

        with mock.patch.object(pathlib.Path, 'read_bytes', altered), contextlib.redirect_stderr(io.StringIO()) as errors:
            self.assertEqual(generate.main(['--check']), 1)
        self.assertIn('icon_names.inc', errors.getvalue())


class LiteralLintTest(unittest.TestCase):
    def test_detects_svg_polygon_literals(self):
        for value in (
            '<polygon points="0,0 24,0 12,24"/>',
            "<polyline\n points='-.5,+1e1 2.5,-3 4,5' />",
            '<polygon points={"0 0 24 0 12 24"} />',
            '<polyline points={`0,0 12,24`} />',
        ):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui'))
        for value in (
            '<polygon points={coordinates} />',
            '<polygon points={makePoints("0,0 24,0")} />',
            '<polygon points={"0,0 24,0" + extra} />',
            '<polygon points={`0,0 ${edge}`} />',
            '<polygon points="0,0 variable" />',
            '<polygon /><other points="0,0 1,1" />',
        ):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui'))

    def test_scans_svg_polygon_literals(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'web'
            source.mkdir()
            (source / 'controls.tsx').write_text('const icon = <svg>\n<polygon points={"0,0 24,0 12,24"}/>\n</svg>')
            self.assertEqual(check_literals.check(root), ['web/controls.tsx:2: literal icon path'])

    def test_website_art_is_not_a_control_icon(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            art = root / 'tools/site/public/brand'
            art.mkdir(parents=True)
            (art / 'mark.svg').write_text('<svg><path d="M1 2h3"/></svg>\n', encoding='utf-8')
            self.assertEqual(check_literals.check(root), [])

    def test_website_illustration_exceptions_are_exact(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            drawing = '<svg><path d="M1 2h3"/></svg>'
            for art, control in (
                ('tools/site/public/scene.svg', 'tools/site/public/scene.svg-button.svg'),
                ('tools/site/src/website/Landscape.astro', 'tools/site/src/website/Control.astro'),
            ):
                with self.subTest(art=art):
                    path = root / art
                    path.parent.mkdir(parents=True)
                    path.write_text(drawing, encoding='utf-8')
                    (root / control).write_text(f'<button>{drawing}</button>', encoding='utf-8')
                    self.assertEqual(set(check_literals.check(root)), {f'{control}:1: literal icon path'})
                    (root / control).unlink()

    def test_detects_swift_path_rectangle_initializers(self):
        for value in (
            'Path(ellipseIn: CGRect(x: 2, y: 2, width: 20, height: 20))',
            'Path(\n CGRect(x: -0.5, y: +1e1, width: 2.5, height: 3)\n)',
            'Path(ellipseIn: .init(x: 1, y: 2, width: 3, height: 4))',
            'Path(ellipseIn: CGRect(x: 1_000, y: 0, width: 2_4, height: 2.4e1_0))',
        ):
            with self.subTest(value=value):
                self.assertEqual(len(check_literals.violations(value, 'ui.swift')), 1)
        for value in (
            'CGRect(x: 2, y: 2, width: 20, height: 20)',
            'Path(ellipseIn: bounds)',
            'Path(ellipseIn: CGRect(x: x, y: 2, width: 20, height: 20))',
            'Path(CGRect(x: 2, y: 2, width: 20 * scale, height: 20))',
            'Path(CGRect(x: 2, y: 2, width: 20, height: 20 + inset))',
        ):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui.swift'))
        self.assertFalse(check_literals.violations(
            'Path(ellipseIn: CGRect(x: 2, y: 2, width: 20, height: 20))', 'ui.js'))

    def test_detects_swift_path_rectangle_operations(self):
        for value in (
            'Path(roundedRect: CGRect(x: 1, y: 2, width: 20, height: 18), cornerRadius: 2)',
            'Path(roundedRect: .init(x: -1, y: .5, width: 2e1, height: 18), cornerSize: size)',
            'path.addRect(CGRect(x: 1, y: 2, width: 20, height: 18))',
            'path.addEllipse(in: .init(x: 1, y: 2, width: 20, height: 18))',
            'path.addRoundedRect(in: CGRect(x: 1, y: 2, width: 20, height: 18), cornerSize: size)',
        ):
            with self.subTest(value=value):
                self.assertEqual(len(check_literals.violations(value, 'ui.swift')), 1)
        for value in (
            'Path(roundedRect: bounds, cornerRadius: 2)',
            'path.addRect(bounds)',
            'path.addEllipse(in: CGRect(x: x, y: 2, width: 20, height: 18))',
            'path.addRoundedRect(in: CGRect(x: 1, y: 2, width: 20 * scale, height: 18), cornerSize: size)',
        ):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui.swift'))
        self.assertFalse(check_literals.violations(
            'path.addRect(CGRect(x: 1, y: 2, width: 20, height: 18))', 'ui.js'))

    def test_scans_swift_rectangle_operations(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'antumbra/apple'
            source.mkdir(parents=True)
            (source / 'Controls.swift').write_text(
                'let path = Path()\n'
                'path.addEllipse(in: CGRect(x: 1, y: 2, width: 20, height: 18))\n'
                'path.addRect(bounds)\n')
            self.assertEqual(check_literals.check(root), ['antumbra/apple/Controls.swift:2: literal icon path'])

    def test_detects_swift_arc_literals(self):
        for value in (
            'path.addArc(center: CGPoint(x: 12, y: 12), radius: 8, startAngle: 0, endAngle: .pi, clockwise: false)',
            'path.addRelativeArc(\n center: .init(x: -.5, y: 1e1),\n radius: +2.5, startAngle: 0, delta: .pi)',
        ):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui'))
        for value in (
            'path.addArc(center: position, radius: radius, startAngle: 0, endAngle: .pi, clockwise: false)',
            'path.addArc(center: CGPoint(x: 1, y: 2), radius: 8 * scale, startAngle: 0, endAngle: .pi, clockwise: false)',
        ):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui'))

    def test_detects_core_graphics_path_literals(self):
        for value in (
            'CGPathMoveToPoint(path, NULL, 12, 12)',
            'CGPathAddLineToPoint(path, NULL, 12, 20)',
            'CGPathAddQuadCurveToPoint(path, NULL,\n  -1.5, 2e1, 3, 4)',
            'CGPathAddCurveToPoint(path, &transform, 1, 2, 3, 4, 5, 6)',
            'CGContextMoveToPoint(context, 12, 12)',
            'CGContextAddLineToPoint(context, +1.25f, -.5f)',
            'CGContextAddQuadCurveToPoint(context, 1, 2, 3, 4)',
            'CGContextAddCurveToPoint(context, 1, 2, 3, 4, 5, 6)',
        ):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui'))
        for value in (
            'CGPathMoveToPoint(path, NULL, x, 12)',
            'CGPathAddLineToPoint(path, NULL, 1 * scale, 2)',
            'CGContextAddCurveToPoint(context, 1, 2, 3, 4, x, 6)',
        ):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui'))

    def test_scans_core_graphics_path_literals(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'penumbra/apple'
            source.mkdir(parents=True)
            (source / 'Icon.mm').write_text(
                'CGPathMoveToPoint(path, NULL, 12, 12);\n'
                'CGContextAddLineToPoint(context, x, 12);'
            )
            self.assertEqual(check_literals.check(root), ['penumbra/apple/Icon.mm:1: literal icon path'])

    def test_scans_swift_arc_literals(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'antumbra/apple'
            source.mkdir(parents=True)
            (source / 'Controls.swift').write_text('let path = Path()\npath.addArc(center: .init(x: 12, y: 12), radius: 8, startAngle: 0, endAngle: .pi, clockwise: false)')
            self.assertEqual(check_literals.check(root), ['antumbra/apple/Controls.swift:2: literal icon path'])

    def test_detects_vector_paths(self):
        for value in ('<path\n d="M 0 0 L 2 2 Z"/>', '<path android:pathData="M 0 0 L 2 2 Z"/>', 'const shape = "M 0 0 L 2 2 Z";', 'context.moveTo(2, 4);', 'Polygon({{1, 2}, {3, 4}})'):
            self.assertTrue(check_literals.violations(value, 'ui'), value)
        self.assertFalse(check_literals.violations('icon.play "Movie 123"', 'ui'))

    def test_distinguishes_android_paths_from_generated_attributes(self):
        for value in ('android:pathData="M 0 0"', "pathData='m.5-.5'"):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui'))
        for value in ('android:pathData="${path}"', 'android:pathData="([^"]+)"'):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui'))

    def test_detects_compact_svg_path_strings(self):
        for value in ('"m.5-.5h2v3z"', '"M.5.5H2"', '"M+1e1,2. L3 4"', '"M0 0 2 2Z"', '"M 12 34 Z M 5 6"'):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui'))
        for value in ('"Movie 123"', '"M 12 34 items"', '"M 0 0"'):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui'))

    def test_scans_compact_paths_in_renderer_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'web'
            source.mkdir()
            (source / 'controls.tsx').write_text('const path = "m.5-.5h2v3z";')
            self.assertEqual(check_literals.check(root), ['web/controls.tsx:1: literal icon path'])

    def test_scans_canvas_geometry_in_renderer_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'web'
            source.mkdir()
            (source / 'controls.tsx').write_text('context.arc(12, 12, 8, 0, Math.PI * 2);')
            self.assertEqual(check_literals.check(root), ['web/controls.tsx:1: literal icon path'])

    def test_detects_canvas_geometry_literals(self):
        for value in ('context.arc(12, 12, 8, 0, Math.PI * 2)',
                      'context.arcTo(1, 2, 3, 4, 5)',
                      'context.arcTo(1, 2, 3, 4, 5,)',
                      'context.ellipse(12, 12, 8, 5, 0, 0, Math.PI * 2)',
                      'context.rect(-1.5, 2, 20, 18)',
                      'context.rect(2, 3, 20, 18,)',
                      'context.roundRect(2, 3, 20, 18, radius)',
                      'context.roundRect(2, 3, 20, 18)'):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui.ts'))
        for value in ('context.arc(x, y, radius, 0, Math.PI * 2)',
                      'context.arcTo(1, 2, 3, 4, radius)',
                      'context.ellipse(x, y, rx, ry, 0, 0, Math.PI * 2)',
                      'context.rect(x, y, width, height)',
                      'context.roundRect(x, y, width, height, 2)',
                      'context.rect(2 + offset, 3, 20, 18)',
                      'context.arc(12, 12, radius, 0, Math.PI * 2)',
                      'context.ellipse(12, 12, 8, radius, 0, 0, Math.PI * 2)',
                      'context.fillRect(2, 3, 20, 18)',
                      'context.strokeRect(2, 3, 20, 18)',
                      'rect(2, 3, 20, 18)'):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui.ts'))
        self.assertFalse(check_literals.violations('bounds.rect(2, 3, 20, 18)', 'ui.cc'))

    def test_detects_canvas_and_swift_path_literals(self):
        for value in ('context.moveTo(.5, .5)', 'context.lineTo(+1, 2)',
                      'path.move(to: CGPoint(x: -0.5, y: 1))',
                      'path.move(to: .init(x: 1, y: 2))',
                      'path.addLine(to: CGPoint(x: 2, y: 3))',
                      'path.addQuadCurve(to: CGPoint(x: 2, y: 3), control: point)',
                      'path.addCurve(to: CGPoint(x: 2, y: 3), control1: a, control2: b)',
                      'path.addLines([CGPoint(x: 1, y: 2), CGPoint(x: 3, y: 4)])',
                      'path.addLines([\n  .init(x: -1, y: .5),\n  CGPoint(x: 3e1, y: 4),\n])',
                      'path.addLines([position, CGPoint(x: 2, y: 3)])'):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui'))
        for value in ('context.moveTo(x, y)', 'path.move(to: position)',
                      'path.move(to: CGPoint(x: x, y: y))',
                      'path.addLines([CGPoint(x: x, y: y), position])',
                      'path.addLines(points)\nother([CGPoint(x: 1, y: 2)])'):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui'))

    def test_detects_compose_named_path_coordinates(self):
        for value in ('path.moveTo(x = 1f, y = 2f)',
                      'path.lineTo(\n  y = -0.5F,\n  x = +3e1f,\n)',
                      'path.moveTo(x=0.0f,y=24.0f)'):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui.kt'))
        for value in ('path.moveTo(x = x, y = y)',
                      'path.lineTo(x = 1f * scale, y = 2f)',
                      'path.lineTo(x = 1f, y = height)'):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui.kt'))

    def test_scans_compose_named_path_coordinates(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'antumbra'
            source.mkdir()
            (source / 'controls.kt').write_text('path.moveTo(x = 1f, y = 2f)')
            self.assertEqual(check_literals.check(root), ['antumbra/controls.kt:1: literal icon path'])

    def test_detects_relative_and_curve_path_coordinates(self):
        for value in (
            'path.relativeMoveTo(-1f, 2f)',
            'path.relativeLineTo(dx = 1f, dy = 2f)',
            'path.relativeQuadraticTo(dy2 = 4f, dx1 = 1f, dy1 = 2f, dx2 = 3f)',
            'path.quadraticBezierTo(x1 = 1f, y1 = 2f, x2 = 3f, y2 = 4f)',
            'path.cubicTo(\n x1 = 1f, y1 = 2f, x2 = 3f,\n y2 = 4f, x3 = 5f, y3 = 6f,\n)',
            'path.relativeCubicTo(1f, 2f, 3f, 4f, 5f, 6f)',
            'path.rQuadTo(1f, 2f, 3f, 4f)',
            'path.rCubicTo(1f, 2f, 3f, 4f, 5f, 6f)',
        ):
            with self.subTest(value=value):
                self.assertTrue(check_literals.violations(value, 'ui.kt'))
        for value in (
            'path.relativeLineTo(dx = offset, dy = 2f)',
            'path.relativeMoveTo(1f * scale, 2f)',
            'path.relativeCubicTo(1f, 2f, x2, 4f, 5f, 6f)',
            'path.quadraticTo(x1 = 1f, y1 = 2f, x2 = width, y2 = 4f)',
            'path.cubicTo(x1 = 1f * scale, y1 = 2f, x2 = 3f, y2 = 4f, x3 = 5f, y3 = 6f)',
        ):
            with self.subTest(value=value):
                self.assertFalse(check_literals.violations(value, 'ui.kt'))

    def test_scans_compose_named_curve_literals(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'antumbra'
            source.mkdir()
            (source / 'controls.kt').write_text(
                'val path = Path()\n'
                'path.relativeQuadraticTo(dx1 = 1f, dy1 = 2f, dx2 = 3f, dy2 = 4f)'
            )
            self.assertEqual(check_literals.check(root), ['antumbra/controls.kt:2: literal icon path'])

    def test_scans_swift_renderer_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'antumbra/apple'
            source.mkdir(parents=True)
            (source / 'Controls.swift').write_text(
                'path.move(to: CGPoint(x: 1, y: 2))\n'
                'Path(ellipseIn: CGRect(x: 2, y: 2, width: 20, height: 20))\n')
            self.assertEqual(check_literals.check(root), [
                'antumbra/apple/Controls.swift:1: literal icon path',
                'antumbra/apple/Controls.swift:2: literal icon path',
            ])

    def test_repository(self):
        self.assertEqual(check_literals.check(ROOT), [])

    def test_scans_objective_c_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'penumbra/apple'
            source.mkdir(parents=True)
            for suffix in ('.m', '.mm'):
                (source / ('icon' + suffix)).write_text('const char *path = "M 0 0 L 2 2 Z";')
            self.assertEqual(len(check_literals.check(root)), 2)


if __name__ == '__main__':
    unittest.main()
