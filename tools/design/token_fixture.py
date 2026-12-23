import pathlib
import shutil

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]


def copy_sources(root):
    shutil.copytree(REPOSITORY / "themes/classic/tokens", root / "themes/classic/tokens")
    resolver = root / "tools/design/classic.resolver.json"
    resolver.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(REPOSITORY / "tools/design/classic.resolver.json", resolver)
