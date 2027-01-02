import argparse
import pathlib
import shutil
import subprocess
import tempfile


OPENSSL = "/usr/bin/openssl"
PASSPHRASE = "lux-fixture"
VALID_DAYS = "2"
KEY_BITS = "2048"
ROOT = "root.pem"
TRUSTED = "trusted.p12"
UNTRUSTED = "untrusted.p12"
ROOT_CONFIG = """[req]
distinguished_name = subject
x509_extensions = extensions
prompt = no
[subject]
CN = Lux loopback fixture root
[extensions]
basicConstraints = critical, CA:TRUE, pathlen:0
keyUsage = critical, keyCertSign
subjectKeyIdentifier = hash
nameConstraints = critical, permitted;IP:127.0.0.1/255.255.255.255, permitted;DNS:localhost
"""
LEAF_CONFIG = """[req]
distinguished_name = subject
prompt = no
[subject]
CN = 127.0.0.1
[extensions]
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
subjectAltName = IP:127.0.0.1, DNS:localhost
"""


def run(command):
    subprocess.run(command, check=True, capture_output=True, text=True)


def private_key(openssl, path):
    run([openssl, "genrsa", "-out", str(path), KEY_BITS])


def self_signed(openssl, key, config, output):
    run([
        openssl, "req", "-new", "-x509", "-sha256", "-days", VALID_DAYS,
        "-key", str(key), "-config", str(config), "-extensions", "extensions",
        "-out", str(output),
    ])


def issued(openssl, work, key, config, root, root_key, output):
    request = work / "leaf.csr"
    run([
        openssl, "req", "-new", "-sha256", "-key", str(key), "-config", str(config),
        "-out", str(request),
    ])
    run([
        openssl, "x509", "-req", "-sha256", "-days", VALID_DAYS, "-in", str(request),
        "-CA", str(root), "-CAkey", str(root_key), "-CAcreateserial",
        "-extfile", str(config), "-extensions", "extensions", "-out", str(output),
    ])


def identity(openssl, key, certificate, output):
    run([
        openssl, "pkcs12", "-export", "-inkey", str(key), "-in", str(certificate),
        "-name", output.stem, "-passout", f"pass:{PASSPHRASE}",
        "-keypbe", "PBE-SHA1-3DES", "-certpbe", "PBE-SHA1-3DES", "-macalg", "sha1",
        "-out", str(output),
    ])


def generate(output, openssl=OPENSSL):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        work = pathlib.Path(scratch)
        root_config = work / "root.cnf"
        leaf_config = work / "leaf.cnf"
        root_config.write_text(ROOT_CONFIG, encoding="utf-8")
        leaf_config.write_text(LEAF_CONFIG, encoding="utf-8")
        root_key = work / "root.key"
        private_key(openssl, root_key)
        self_signed(openssl, root_key, root_config, work / ROOT)
        trusted_key = work / "trusted.key"
        private_key(openssl, trusted_key)
        issued(openssl, work, trusted_key, leaf_config, work / ROOT, root_key,
               work / "trusted.pem")
        identity(openssl, trusted_key, work / "trusted.pem", work / TRUSTED)
        untrusted_key = work / "untrusted.key"
        private_key(openssl, untrusted_key)
        self_signed(openssl, untrusted_key, leaf_config, work / "untrusted.pem")
        identity(openssl, untrusted_key, work / "untrusted.pem", work / UNTRUSTED)
        for name in (ROOT, TRUSTED, UNTRUSTED):
            shutil.copyfile(work / name, output / name)
    return output / ROOT


def trust(simulator, root):
    run(["xcrun", "simctl", "keychain", simulator, "add-root-cert", str(root)])


def main(arguments=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("--simulator")
    options = parser.parse_args(arguments)
    root = generate(options.output.resolve())
    if options.simulator:
        trust(options.simulator, root)


if __name__ == "__main__":
    main()
