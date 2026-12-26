import hashlib
import pathlib
import re
import tempfile
import unittest

import vast_corpus


BODY = b"<VAST version=\"4.0\"/>"
MODEL = {"version": "4.0", "ads": []}


def manifest(name="VAST 4.0 Samples/a b.xml", body=BODY, model=MODEL):
    return {"repository": "owner/name", "commit": "c" * 40,
            "samples": {name: {"sha256": hashlib.sha256(body).hexdigest(), "model": model}}}


class RedactionTest(unittest.TestCase):
    def test_keeps_vocabulary_and_digests_everything_else(self):
        model = {"adType": "video", "event": "start", "id": "8465", "url": "https://example.test/a",
                 "impressions": ["https://example.test/b"], "registry": "Ad-ID", "codec": "",
                 "vendor": "", "width": 640, "wrapper": False, "sequence": None}
        redacted = vast_corpus.redact(model)
        self.assertEqual(
            {key: redacted[key] for key in ("adType", "event", "registry", "codec", "vendor",
                                            "width", "wrapper", "sequence")},
            {"adType": "video", "event": "start", "registry": "Ad-ID", "codec": "", "vendor": "",
             "width": 640, "wrapper": False, "sequence": None})
        for value in (redacted["id"], redacted["url"], redacted["impressions"][0]):
            self.assertRegex(value, r"^sha256:[0-9a-f]{16}$")
        self.assertNotEqual(redacted["url"], redacted["impressions"][0])


class FetchTest(unittest.TestCase):
    def test_downloads_each_sample_from_the_pinned_commit(self):
        requested = []
        with tempfile.TemporaryDirectory() as directory:
            target = pathlib.Path(directory)
            vast_corpus.fetch(manifest(), target, lambda url: requested.append(url) or BODY)
            self.assertEqual((target / "VAST 4.0 Samples/a b.xml").read_bytes(), BODY)
        self.assertEqual(requested, [
            "https://raw.githubusercontent.com/owner/name/" + "c" * 40
            + "/VAST%204.0%20Samples/a%20b.xml"])

    def test_refuses_a_response_with_another_digest(self):
        with tempfile.TemporaryDirectory() as directory:
            target = pathlib.Path(directory)
            with self.assertRaisesRegex(vast_corpus.CorpusError, "sha256"):
                vast_corpus.fetch(manifest(), target, lambda url: b"changed")
            self.assertEqual(list(target.rglob("*.xml")), [])

    def test_refuses_a_name_outside_the_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in ("../escape.xml", "/escape.xml"):
                with self.subTest(name=name), self.assertRaises(vast_corpus.CorpusError):
                    vast_corpus.fetch(manifest(name=name), pathlib.Path(directory), lambda url: BODY)


class CheckTest(unittest.TestCase):
    def run_check(self, parse, body=BODY, golden=None):
        golden = golden or manifest()
        with tempfile.TemporaryDirectory() as directory:
            target = pathlib.Path(directory)
            sample = target / "VAST 4.0 Samples/a b.xml"
            sample.parent.mkdir(parents=True)
            sample.write_bytes(body)
            return vast_corpus.check(golden, target, parse)

    def test_accepts_the_expected_model(self):
        self.assertEqual(self.run_check(lambda path: MODEL), [])

    def test_reports_a_model_that_differs(self):
        failures = self.run_check(lambda path: {"version": "4.1", "ads": []})
        self.assertEqual(len(failures), 1)
        self.assertIn("model differs", failures[0])
        self.assertIn('+ "version": "4.1"', failures[0])

    def test_reports_a_parser_failure(self):
        def parse(path):
            raise vast_corpus.CorpusError("parser exit 1: VAST-100")

        self.assertIn("VAST-100", self.run_check(parse)[0])

    def test_reports_a_sample_that_changed_on_disk(self):
        self.assertIn("sha256", self.run_check(lambda path: MODEL, body=b"other")[0])

    def test_reports_a_missing_sample(self):
        golden = manifest(name="VAST 4.0 Samples/absent.xml")
        self.assertEqual(len(self.run_check(lambda path: MODEL, golden=golden)), 1)

    def test_recording_redacts_the_parsed_model(self):
        with tempfile.TemporaryDirectory() as directory:
            target = pathlib.Path(directory)
            (target / "a.xml").write_bytes(BODY)
            recorded = vast_corpus.record(manifest(name="a.xml"), target, lambda path: {"id": "x"})
        self.assertEqual(recorded["samples"]["a.xml"]["model"], {"id": vast_corpus.digest("x")})


class CommittedGoldenTest(unittest.TestCase):
    def setUp(self):
        self.golden = vast_corpus.load_golden(vast_corpus.GOLDEN)

    def test_covers_every_vast_four_sample_at_one_commit(self):
        self.assertRegex(self.golden["commit"], r"^[0-9a-f]{40}$")
        counts = {}
        for name in self.golden["samples"]:
            directory = name.split("/")[0]
            counts[directory] = counts.get(directory, 0) + 1
        self.assertEqual(counts, {"VAST 4.0 Samples": 16, "VAST 4.1 Samples": 18,
                                  "VAST 4.2 Samples": 15})

    def test_holds_no_free_text_from_the_samples(self):
        for name, sample in self.golden["samples"].items():
            with self.subTest(sample=name):
                self.assert_redacted(sample["model"], None)

    def assert_redacted(self, value, key):
        if isinstance(value, dict):
            for name, item in value.items():
                self.assert_redacted(item, name)
        elif isinstance(value, list):
            for item in value:
                self.assert_redacted(item, key)
        elif isinstance(value, str) and key not in vast_corpus.VOCABULARY_KEYS and value:
            self.assertTrue(re.fullmatch(r"sha256:[0-9a-f]{16}", value), (key, value))


if __name__ == "__main__":
    unittest.main()
