import io
import pathlib
import sys
import xml.etree.ElementTree as ET
import zipfile


ANDROID = pathlib.Path(__file__).resolve().parents[2] / "antumbra/android"
MODULES = ("core", "compose", "ima", "session")


def check_entries(archive):
    for entry in archive.namelist():
        path = pathlib.PurePosixPath(entry)
        if (
            "desugar_jdk_libs" in entry
            or "j$" in path.parts
            or ("java" in path.parts and path.suffix == ".class")
            or path.suffix == ".dex"
        ):
            raise ValueError(f"unexpected desugaring payload in {entry}")


def check_aar(aar):
    with zipfile.ZipFile(aar) as archive:
        check_entries(archive)
        for entry in archive.namelist():
            if entry.endswith(".jar"):
                with zipfile.ZipFile(io.BytesIO(archive.read(entry))) as packaged_jar:
                    check_entries(packaged_jar)


def check_pom(pom):
    dependencies = {
        (dependency.findtext("{*}groupId"), dependency.findtext("{*}artifactId"))
        for dependency in ET.parse(pom).iterfind(".//{*}dependency")
    }
    if any(artifact and "desugar_jdk_libs" in artifact for _, artifact in dependencies):
        raise ValueError("release POM declares a test-only desugaring dependency")
    if ("com.google.ads.interactivemedia.v3", "interactivemedia") not in dependencies:
        raise ValueError("IMA release POM is missing the IMA SDK dependency")
    if ("cat.lux", "lux-core") not in dependencies:
        raise ValueError("IMA release POM must depend on cat.lux:lux-core")


def main():
    for module in MODULES:
        aar = ANDROID / module / f"build/outputs/aar/lux-{module}-release.aar"
        try:
            check_aar(aar)
        except (OSError, ValueError, zipfile.BadZipFile) as error:
            print(f"{aar}: {error}", file=sys.stderr)
            return 1
    pom = ANDROID / "ima/build/publications/release/pom-default.xml"
    try:
        check_pom(pom)
    except (OSError, ValueError, ET.ParseError) as error:
        print(f"{pom}: {error}", file=sys.stderr)
        return 1
    print("Release AARs and the IMA POM are free of the test desugaring dependency")
    return 0


if __name__ == "__main__":
    sys.exit(main())
