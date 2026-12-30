import json

SOURCE_PATH = "ui/up_next.json"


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
