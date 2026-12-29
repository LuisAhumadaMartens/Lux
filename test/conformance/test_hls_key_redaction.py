import base64
import unittest

from evidence_playback import HarnessError
from hls_key_redaction import check, leaked_forms

KEY = bytes(range(0xF0, 0x100))
LOGS = b"segment key requested url=a\nsegment key received bytes=16\n"
TRACE = b"log_floor 0\n1 1 I net key_requested\n2 1 I net key_received\n"


class KeyRedactionCheckTest(unittest.TestCase):
    def test_a_capture_with_key_activity_and_no_key_passes(self):
        check(KEY, LOGS, TRACE)

    def test_every_form_of_the_key_is_found(self):
        forms = {
            "raw bytes": KEY,
            "hexadecimal": KEY.hex().upper().encode(),
            "base64": base64.b64encode(KEY),
            "URL-safe base64": base64.urlsafe_b64encode(KEY),
        }
        for name, form in forms.items():
            with self.subTest(name=name):
                self.assertIn(name, leaked_forms(KEY, b"key=" + form + b"\n"))

    def test_separated_hexadecimal_is_found(self):
        for text in (KEY.hex(" "), KEY.hex(":"), ", ".join(f"0x{byte:02X}" for byte in KEY)):
            with self.subTest(text=text):
                self.assertEqual(leaked_forms(KEY, text.encode()), ["hexadecimal"])

    def test_the_key_in_either_stream_fails(self):
        for logs, trace in ((LOGS + KEY, TRACE), (LOGS, TRACE + KEY.hex().encode())):
            with self.assertRaisesRegex(HarnessError, "contains the key"):
                check(KEY, logs, trace)

    def test_a_capture_without_key_activity_fails(self):
        for logs, trace in (
                (b"", TRACE),
                (LOGS, b"log_floor 0\n1 1 I net key_requested\n"),
                (LOGS, b"")):
            with self.assertRaisesRegex(HarnessError, "no key fetch activity"):
                check(KEY, logs, trace)

    def test_compiled_out_debug_records_are_not_required(self):
        check(KEY, b"", TRACE.replace(b"log_floor 0", b"log_floor 2"))


if __name__ == "__main__":
    unittest.main()
