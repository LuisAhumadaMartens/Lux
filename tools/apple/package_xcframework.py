import argparse
import hashlib
import pathlib
import plistlib
import sys
import zipfile

LEGAL_FILES = ("LICENSE", "THIRD_PARTY.md")
FIXED_TIME = (1980, 1, 1, 0, 0, 0)


class PackageError(ValueError):
    pass


def entries(framework, root):
    if not (framework / "Info.plist").is_file():
        raise PackageError(f"{framework.name} has no Info.plist")
    with (framework / "Info.plist").open("rb") as file:
        libraries = plistlib.load(file).get("AvailableLibraries", [])
    if not libraries:
        raise PackageError(f"{framework.name} lists no libraries")
    for library in libraries:
        path = framework / library["LibraryIdentifier"] / library["LibraryPath"]
        if not path.is_dir():
            raise PackageError(f"{framework.name} is missing {path.relative_to(framework)}")
    listed = []
    for legal in LEGAL_FILES:
        path = root / legal
        if not path.is_file() or path.stat().st_size == 0:
            raise PackageError(f"{legal} is missing or empty")
        listed.append((path, legal))
    for path in sorted(framework.rglob("*")):
        if path.is_symlink():
            raise PackageError(f"{path.relative_to(framework.parent)} is a symbolic link")
        if path.is_file():
            listed.append((path, path.relative_to(framework.parent).as_posix()))
    return listed


def write_archive(listed, archive):
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as output:
        for path, name in listed:
            info = zipfile.ZipInfo(name, FIXED_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o755 if path.stat().st_mode & 0o111 else 0o644) << 16
            output.writestr(info, path.read_bytes())


def check_archive(archive, framework_name):
    with zipfile.ZipFile(archive) as packed:
        names = set(packed.namelist())
        if packed.testzip() is not None:
            raise PackageError(f"{archive.name} has a damaged entry")
    for required in (*LEGAL_FILES, f"{framework_name}/Info.plist"):
        if required not in names:
            raise PackageError(f"{archive.name} lacks {required}")


def checksum(archive):
    return hashlib.sha256(archive.read_bytes()).hexdigest()


def package(framework, output, root):
    output.mkdir(parents=True, exist_ok=True)
    archive = output / f"{framework.name}.zip"
    write_archive(entries(framework, root), archive)
    check_archive(archive, framework.name)
    digest = checksum(archive)
    (output / f"{archive.name}.sha256").write_text(f"{digest}  {archive.name}\n", encoding="utf-8")
    return archive, digest


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Archive an XCFramework with its notices and write the SwiftPM checksum, without publishing.")
    parser.add_argument("framework", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--root", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parents[2])
    args = parser.parse_args(argv)
    try:
        archive, digest = package(args.framework.resolve(), args.output, args.root)
    except PackageError as error:
        print(error, file=sys.stderr)
        return 1
    print(f"{archive} {digest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
