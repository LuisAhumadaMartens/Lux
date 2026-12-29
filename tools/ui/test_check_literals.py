import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import check_literals


class ViolationTest(unittest.TestCase):
    def test_accepts_token_reads_and_structural_numbers(self):
        text = "float half = style.tight / 2;\nconst float a = 0.5F + 1;\n"
        self.assertEqual(check_literals.violations_in(text, "x.cc"), [])

    def test_rejects_pixel_sizes(self):
        problems = check_literals.violations_in("float pad = 16.0F;\n", "x.cc")
        self.assertEqual(len(problems), 1)
        self.assertIn("16.0", problems[0])

    def test_rejects_integer_sizes_and_decimals(self):
        self.assertEqual(len(check_literals.violations_in("int w = 44;\n", "x.cc")), 1)
        self.assertEqual(len(check_literals.violations_in("float o = 0.48F;\n", "x.cc")), 1)

    def test_rejects_hex_colours_in_either_form(self):
        self.assertEqual(len(check_literals.violations_in('auto c = "#0ea5e9";\n', "x.cc")), 1)
        self.assertEqual(len(check_literals.violations_in("auto c = 0xff0ea5e9;\n", "x.cc")), 1)

    def test_rejects_colours_built_from_literals(self):
        text = "Rgba c{0.1F, 0.2F, 0.3F, 1.0F};\n"
        self.assertTrue(check_literals.violations_in(text, "x.cc"))
        self.assertTrue(check_literals.violations_in("auto c = Srgb(1, 1, 1);\n", "x.cc"))

    def test_ignores_includes_and_string_contents(self):
        text = '#include "a/b2.h"\nstd::string s = "icon 16";\n'
        self.assertEqual(check_literals.violations_in(text, "x.cc"), [])


class GpuTypeTest(unittest.TestCase):
    def test_rejects_the_header_and_every_type(self):
        text = "#include <SDL3/SDL_gpu.h>\nSDL_GPUTexture* texture = nullptr;\n"
        self.assertEqual(len(check_literals.gpu_violations_in(text, "x.cc")), 2)

    def test_accepts_other_sdl_headers(self):
        text = "#include <SDL3/SDL_events.h>\nSDL_Rect rect{};\n"
        self.assertEqual(check_literals.gpu_violations_in(text, "x.cc"), [])

    def test_scans_headers_and_sources_under_the_directory(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / check_literals.STYLE_DIRECTORY / "internal_include"
            source.mkdir(parents=True)
            (source / "a.h").write_text("SDL_GPUDevice* device;\n")
            (source / "b.txt").write_text("SDL_GPUDevice* device;\n")
            problems = check_literals.gpu_problems(root)
            self.assertEqual(len(problems), 1)
            self.assertIn("internal_include/a.h", problems[0])

    def test_rejects_the_header_and_a_type_in_objective_cpp_sources(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / check_literals.STYLE_DIRECTORY
            source.mkdir(parents=True)
            (source / "header_mac.mm").write_text("#import <SDL3/SDL_gpu.h>\n")
            (source / "type_mac.mm").write_text("SDL_GPUDevice* device = nullptr;\n")
            problems = check_literals.gpu_problems(root)
            self.assertEqual([p.split(":")[0].rsplit("/", 1)[1] for p in problems],
                             ["header_mac.mm", "type_mac.mm"])


class GeneratedTokenValueTest(unittest.TestCase):
    def test_rejects_the_header_the_resolver_and_a_field(self):
        for line in ('#include "lux/design_tokens/design_tokens.h"\n',
                     "auto tokens = design_tokens::Resolve();\n",
                     "float gap = tokens.lux_token_spacing_ssmall;\n"):
            self.assertEqual(len(check_literals.token_violations_in(line, "x.cc")), 1, line)

    def test_accepts_token_identifiers(self):
        text = '#include "lux/design_tokens/theme_ids.h"\nauto id = design_tokens::TokenId::kSpacingSmall;\n'
        self.assertEqual(check_literals.token_violations_in(text, "x.cc"), [])


class RepositoryTest(unittest.TestCase):
    def test_the_renderer_style_code_passes(self):
        self.assertEqual(check_literals.check(check_literals.ROOT), [])

    def test_missing_files_fail(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual(len(check_literals.check(pathlib.Path(directory))), 6)


if __name__ == "__main__":
    unittest.main()
