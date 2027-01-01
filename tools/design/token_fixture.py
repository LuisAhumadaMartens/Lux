import pathlib
import shutil

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]


def copy_sources(root):
    shutil.copytree(REPOSITORY / "tools/design/tokens", root / "tools/design/tokens")
    resolver = root / "tools/design/tokens.resolver.json"
    resolver.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(REPOSITORY / "tools/design/tokens.resolver.json", resolver)
