import json
import sys
from pathlib import Path

SOURCES = (
    ("ecdsa_p256_sha256", "ecdsa_secp256r1_sha256_test.json"),
    ("ecdsa_p384_sha384", "ecdsa_secp384r1_sha384_test.json"),
    ("ed25519", "ed25519_test.json"),
    ("ecdsa_p384_sha256", "ecdsa_secp384r1_sha256_test.json"),
)


def field(value):
    return value if value else "-"


def convert(source_directory, output):
    lines = []
    for algorithm, name in SOURCES:
        document = json.loads((Path(source_directory) / name).read_text())
        for group in document["testGroups"]:
            lines.append(f"G {algorithm} {group['publicKeyDer']}")
            for test in group["tests"]:
                lines.append(
                    f"T {test['tcId']} {test['result']} "
                    f"{field(test['msg'])} {field(test['sig'])}"
                )
    Path(output).write_text("\n".join(lines) + "\n")


def main(argv):
    if len(argv) != 3:
        print("usage: wycheproof_fixtures.py <testvectors_v1 directory> <output>")
        return 2
    convert(argv[1], argv[2])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
