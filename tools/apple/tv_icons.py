import argparse
import json
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
MARK = pathlib.Path("brand/lux-mark.svg")
BRAND_ASSETS = "App Icon & Top Shelf Image"
PLATE = "#10131A"
INFO = {"author": "xcode", "version": 1}
ICONS = (("App Icon", (400, 240)), ("App Icon - App Store", (1280, 768)))
TOP_SHELVES = (("top-shelf-image", (1920, 720)), ("top-shelf-image-wide", (2320, 720)))


def artwork(mark, size, plate, foreground):
    width, height = size
    body = ""
    if plate:
        body += f'<rect width="{width}" height="{height}" fill="{PLATE}"/>'
    if foreground:
        paths = mark[mark.index(">") + 1:mark.rindex("</svg>")]
        body += (f'<g transform="translate({width / 2:g} {height / 2:g}) '
                 f'scale({height / 690!r}) translate(-483.5 -498)">{paths}</g>')
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
            f'viewBox="0 0 {width} {height}">{body}</svg>\n')


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def write_contents(folder, contents):
    write(folder / "Contents.json",
          json.dumps({**contents, "info": INFO}, indent=2) + "\n")


def write_image_set(folder, svg):
    write(folder / "image.svg", svg)
    write_contents(folder, {"images": [{"filename": "image.svg", "idiom": "tv"}]})


def generate(catalog, root=ROOT):
    mark = (root / MARK).read_text(encoding="utf-8")
    brand_assets = catalog / f"{BRAND_ASSETS}.brandassets"
    write_contents(catalog, {})
    assets = []
    for name, size in ICONS:
        stack = brand_assets / f"{name}.imagestack"
        layers = (("Foreground", False, True), ("Background", True, False))
        write_contents(stack, {"layers": [
            {"filename": f"{layer}.imagestacklayer"} for layer, _, _ in layers
        ]})
        for layer, plate, foreground in layers:
            folder = stack / f"{layer}.imagestacklayer"
            write_contents(folder, {})
            write_image_set(folder / "Content.imageset",
                            artwork(mark, size, plate, foreground))
        assets.append({"filename": stack.name, "idiom": "tv",
                       "role": "primary-app-icon", "size": f"{size[0]}x{size[1]}"})
    for role, size in TOP_SHELVES:
        folder = brand_assets / f"{role}.imageset"
        write_image_set(folder, artwork(mark, size, True, True))
        assets.append({"filename": folder.name, "idiom": "tv",
                       "role": role, "size": f"{size[0]}x{size[1]}"})
    write_contents(brand_assets, {"assets": assets})


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=pathlib.Path, required=True)
    generate(parser.parse_args(argv).output)


if __name__ == "__main__":
    main()
