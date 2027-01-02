import io
import unittest
import zipfile

import check_desugar_isolation as checker


def zip_with(entries):
    output = io.BytesIO()
    with zipfile.ZipFile(output, "w") as archive:
        for path, contents in entries.items():
            archive.writestr(path, contents)
    output.seek(0)
    return output


IMA_SDK = ("com.google.ads.interactivemedia.v3", "interactivemedia")
LUX_CORE = ("cat.lux", "lux-core")


def pom_with(coordinates):
    dependencies = "".join(
        f"<dependency><groupId>{group}</groupId><artifactId>{artifact}</artifactId></dependency>"
        for group, artifact in coordinates
    )
    return io.StringIO(
        f'<project xmlns="http://maven.apache.org/POM/4.0.0">'
        f"<dependencies>{dependencies}</dependencies></project>"
    )


class DesugarIsolationTest(unittest.TestCase):
    def test_allows_the_provider_and_its_sdk_dependency(self):
        classes = zip_with({"cat/lux/ima/LuxImaAds.class": b""})
        checker.check_aar(zip_with({"classes.jar": classes.getvalue()}))
        checker.check_pom(pom_with([IMA_SDK, LUX_CORE]))

    def test_rejects_desugaring_jar(self):
        with self.assertRaisesRegex(ValueError, "desugar_jdk_libs"):
            checker.check_aar(zip_with({"libs/desugar_jdk_libs-2.1.5.jar": b""}))

    def test_rejects_desugared_classes_inside_a_jar(self):
        classes = zip_with({"j$/time/Duration.class": b""})
        with self.assertRaisesRegex(ValueError, "unexpected desugaring payload"):
            checker.check_aar(zip_with({"classes.jar": classes.getvalue()}))

    def test_rejects_desugaring_dependency_in_the_pom(self):
        with self.assertRaisesRegex(ValueError, "test-only desugaring dependency"):
            checker.check_pom(pom_with([IMA_SDK, LUX_CORE, ("com.android.tools", "desugar_jdk_libs")]))

    def test_rejects_the_gradle_project_name_as_the_core_artefact(self):
        with self.assertRaisesRegex(ValueError, "cat.lux:lux-core"):
            checker.check_pom(pom_with([IMA_SDK, ("cat.lux", "core")]))
