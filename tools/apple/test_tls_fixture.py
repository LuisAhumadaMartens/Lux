import pathlib
import subprocess
import tempfile
import unittest
from unittest import mock

import tls_fixture


def openssl(*arguments):
    return subprocess.run(
        [tls_fixture.OPENSSL, *arguments], check=False, capture_output=True, text=True
    )


def certificate(directory, bundle):
    exported = openssl(
        "pkcs12", "-in", str(directory / bundle), "-nokeys",
        "-passin", f"pass:{tls_fixture.PASSPHRASE}",
    )
    if exported.returncode != 0:
        raise AssertionError(exported.stderr)
    path = directory / f"{bundle}.pem"
    path.write_text(exported.stdout, encoding="utf-8")
    return path


class TlsFixtureTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.output = pathlib.Path(scratch.name) / "fixture"

    def test_only_the_root_and_the_two_identities_are_kept(self):
        root = tls_fixture.generate(self.output)
        self.assertEqual(root, self.output / tls_fixture.ROOT)
        self.assertEqual(
            sorted(path.name for path in self.output.iterdir()),
            [tls_fixture.ROOT, tls_fixture.TRUSTED, tls_fixture.UNTRUSTED],
        )
        self.assertNotIn("PRIVATE KEY", root.read_text(encoding="utf-8"))

    def test_the_trusted_identity_chains_to_the_root_as_a_loopback_server(self):
        root = tls_fixture.generate(self.output)
        leaf = certificate(self.output, tls_fixture.TRUSTED)
        verified = openssl("verify", "-purpose", "sslserver", "-CAfile", str(root), str(leaf))
        self.assertEqual(verified.returncode, 0, verified.stdout + verified.stderr)
        text = openssl("x509", "-in", str(leaf), "-noout", "-text").stdout
        self.assertIn("IP Address:127.0.0.1", text)
        self.assertIn("DNS:localhost", text)
        self.assertIn("TLS Web Server Authentication", text)

    def test_the_root_signs_loopback_names_only(self):
        root = tls_fixture.generate(self.output)
        text = openssl("x509", "-in", str(root), "-noout", "-text").stdout
        self.assertIn("Name Constraints: critical", text)
        self.assertIn("IP:127.0.0.1/255.255.255.255", text)
        self.assertIn("DNS:localhost", text)
        self.assertIn("pathlen:0", text)

    def test_identities_hold_rsa_keys_that_every_importer_accepts(self):
        tls_fixture.generate(self.output)
        for bundle in (tls_fixture.TRUSTED, tls_fixture.UNTRUSTED):
            exported = openssl(
                "pkcs12", "-in", str(self.output / bundle), "-nocerts", "-nodes",
                "-passin", f"pass:{tls_fixture.PASSPHRASE}",
            )
            self.assertEqual(exported.returncode, 0, exported.stderr)
            key = self.output / f"{bundle}.key"
            key.write_text(exported.stdout, encoding="utf-8")
            checked = openssl("rsa", "-in", str(key), "-check", "-noout")
            self.assertEqual(checked.returncode, 0, checked.stderr)
            text = openssl("rsa", "-in", str(key), "-noout", "-text").stdout
            self.assertIn(f"({tls_fixture.KEY_BITS} bit", text)

    def test_the_untrusted_identity_does_not_chain_to_the_root(self):
        root = tls_fixture.generate(self.output)
        leaf = certificate(self.output, tls_fixture.UNTRUSTED)
        verified = openssl("verify", "-purpose", "sslserver", "-CAfile", str(root), str(leaf))
        self.assertNotEqual(verified.returncode, 0)

    def test_every_run_issues_a_new_root(self):
        first = tls_fixture.generate(self.output).read_text(encoding="utf-8")
        second = tls_fixture.generate(self.output).read_text(encoding="utf-8")
        self.assertNotEqual(first, second)

    def test_private_keys_stay_in_the_scratch_directory(self):
        commands = []

        def record(command, **_):
            commands.append(command)
            pathlib.Path(command[command.index("-out") + 1]).write_text("", encoding="utf-8")

        with mock.patch.object(tls_fixture.subprocess, "run", side_effect=record):
            tls_fixture.generate(self.output)
        keys = [
            pathlib.Path(command[command.index("-out") + 1])
            for command in commands if command[1] == "genrsa"
        ]
        self.assertEqual(len(keys), 3)
        for key in keys:
            self.assertNotIn(self.output, key.parents)
            self.assertFalse(key.exists())
        self.assertTrue(all(command[0] == tls_fixture.OPENSSL for command in commands))

    def test_the_root_is_added_to_the_named_simulator(self):
        with mock.patch.object(tls_fixture, "run") as run, \
                mock.patch.object(tls_fixture, "generate", return_value=self.output / "root.pem"):
            tls_fixture.main(["--output", str(self.output), "--simulator", "booted"])
        run.assert_called_once_with([
            "xcrun", "simctl", "keychain", "booted", "add-root-cert",
            str(self.output / "root.pem"),
        ])

    def test_no_simulator_means_no_trust_change(self):
        with mock.patch.object(tls_fixture, "run") as run, \
                mock.patch.object(tls_fixture, "generate", return_value=self.output / "root.pem"):
            tls_fixture.main(["--output", str(self.output)])
        run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
