import pathlib
import tempfile
import unittest

from check_range_loops import lines, violations


class RangeLoopTest(unittest.TestCase):
    def test_reference_to_converted_literal_is_rejected(self):
        for loop in (
            'for (const std::string& x : {"a", "b"}) {}',
            'for (const std::string_view& x : {"a"}) {}',
            'for (std::string const& x : {"a"}) {}',
            'for (const std::filesystem::path& x : {"a/b"}) {}',
            'for (const std::optional<std::string>& x : {"a"}) {}',
            'for (const std::u8string& x : {u8"a"}) {}',
            'for (const std::string& x : {R"(a)"}) {}',
            'for (const std::string& x : {"a \\"b\\""}) {}',
            'for (const std::string &x\n     : {\n         "a"}) {}',
        ):
            with self.subTest(loop=loop):
                self.assertEqual(lines(loop), [1])

    def test_loops_without_a_temporary_are_accepted(self):
        for loop in (
            'for (std::string_view x : {"a", "b"}) {}',
            'for (const std::string x : {"a"}) {}',
            'for (const auto& x : {"a"}) {}',
            'for (auto const& x : {"a"}) {}',
            'for (const char* const& x : {"a"}) {}',
            'for (const std::string& x : names) {}',
            'for (const std::string& x : {first, second}) {}',
            'for (const std::string& x : {"a"s, "b"s}) {}',
            'for (const std::string_view& x : {"a"sv}) {}',
            'for (const int& x : {1, 2}) {}',
            'for (const std::string& x :\n'
            '     std::vector<std::string>{"a"}) {}',
        ):
            with self.subTest(loop=loop):
                self.assertEqual(lines(loop), [])

    def test_violation_names_the_file_and_line(self):
        with tempfile.TemporaryDirectory() as root:
            (pathlib.Path(root) / "bad_test.cc").write_text(
                'void f() {\n  for (const std::string& x : {"a"}) {\n  }\n}\n')
            found = violations(root, ["bad_test.cc"])
        self.assertEqual(len(found), 1)
        self.assertTrue(found[0].startswith("bad_test.cc:2: error: "))
        self.assertIn("-Wrange-loop-construct", found[0])


if __name__ == "__main__":
    unittest.main()
