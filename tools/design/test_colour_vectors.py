import json
import unittest

import color_gamut
import colour_vectors


def load():
    return json.loads(colour_vectors.VECTORS.read_text(encoding="utf-8"))


class ColourVectorTest(unittest.TestCase):
    def test_the_committed_file_is_what_the_generator_produces(self):
        self.assertEqual(colour_vectors.VECTORS.read_text(encoding="utf-8"), colour_vectors.render())

    def test_every_palette_is_present_and_inside_the_unit_cube(self):
        for case in load()["colours"]:
            with self.subTest(case["name"]):
                self.assertEqual(set(case["palettes"]), set(color_gamut.RGB_SPACES))
                for rgb in case["palettes"].values():
                    self.assertEqual(len(rgb), 3)
                    self.assertTrue(all(0 <= part <= 1 for part in rgb))

    def test_the_generator_maps_each_colour_to_the_recorded_palettes(self):
        for case in load()["colours"]:
            with self.subTest(case["name"]):
                self.assertEqual(colour_vectors.map_all(case["colour"]), case["palettes"])

    def test_rounding_ties_go_to_the_even_digit(self):
        cases = load()["rounding"]
        self.assertGreaterEqual(len(cases), 3)
        for case in cases:
            with self.subTest(case["input"]):
                self.assertEqual(list(color_gamut.rounded(case["input"])), case["output"])
        self.assertEqual(cases[0]["output"], [0.01562, 0.04688, 0.07812])

    def test_the_gamut_edge_cases_sit_on_both_sides_of_the_tolerance(self):
        edges = [case for case in load()["colours"] if "gamut edge" in case["name"]]
        self.assertEqual(len(edges), 4)
        with colour_vectors.contract_transfer():
            for case in edges:
                palette = case["name"].split(" gamut edge")[0]
                xyz = color_gamut.to_xyz("oklch", case["colour"]["components"])
                overshoot = -min(color_gamut.xyz_to_rgb(xyz, palette))
                with self.subTest(case["name"]):
                    if " inside " in case["name"]:
                        self.assertLess(overshoot, colour_vectors.BOUNDARY_TOLERANCE)
                    else:
                        self.assertGreater(overshoot, colour_vectors.BOUNDARY_TOLERANCE)

    def test_the_adr_vector_fails_only_in_rec2020(self):
        case = load()["contrast"][0]
        self.assertAlmostEqual(case["ratios"]["srgb"], 4.556, delta=case["tolerance"])
        self.assertAlmostEqual(case["ratios"]["display-p3"], 4.554, delta=case["tolerance"])
        self.assertAlmostEqual(case["ratios"]["rec2020"], 4.451, delta=case["tolerance"])
        self.assertEqual(colour_vectors.map_all(case["foreground"])["rec2020"],
                         [0.38101, 0.78197, 1.0])

    def test_the_generator_reproduces_every_contrast_ratio(self):
        for case in load()["contrast"]:
            with self.subTest(case["name"]):
                ratios = colour_vectors.contrast(case["foreground"], case["background"])
                for palette, ratio in case["ratios"].items():
                    self.assertAlmostEqual(ratios[palette], ratio, delta=case["tolerance"])

    def test_the_srgb_preview_of_each_pair_reproduces_the_srgb_ratio(self):
        for case in load()["contrast"]:
            with self.subTest(case["name"]):
                preview = case["srgb_preview"]
                first = colour_vectors.relative_luminance(preview["foreground"])
                second = colour_vectors.relative_luminance(preview["background"])
                ratio = (max(first, second) + 0.05) / (min(first, second) + 0.05)
                self.assertAlmostEqual(ratio, case["ratios"]["srgb"], delta=case["tolerance"])

    def test_the_generator_keeps_the_bt2020_curve_for_authored_colours(self):
        self.assertEqual(color_gamut.srgb_fallback("rec2020", [0.5, 0.5, 0.5]),
                         (0.54658, 0.54658, 0.54658))


if __name__ == "__main__":
    unittest.main()
