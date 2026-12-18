import argparse
import codecs
import subprocess
import sys
import unicodedata
from pathlib import Path

ENCODINGS = [
    ("iso-8859-1", "latin-1"),
    ("iso-8859-2", "iso8859_2"),
    ("iso-8859-3", "iso8859_3"),
    ("iso-8859-4", "iso8859_4"),
    ("iso-8859-5", "iso8859_5"),
    ("iso-8859-6", "iso8859_6"),
    ("iso-8859-7", "iso8859_7"),
    ("iso-8859-8", "iso8859_8"),
    ("iso-8859-9", "iso8859_9"),
    ("iso-8859-10", "iso8859_10"),
    ("iso-8859-11", "iso8859_11"),
    ("iso-8859-13", "iso8859_13"),
    ("iso-8859-14", "iso8859_14"),
    ("iso-8859-15", "iso8859_15"),
    ("iso-8859-16", "iso8859_16"),
    ("windows-874", "cp874"),
    ("windows-1250", "cp1250"),
    ("windows-1251", "cp1251"),
    ("windows-1252", "cp1252"),
    ("windows-1253", "cp1253"),
    ("windows-1254", "cp1254"),
    ("windows-1255", "cp1255"),
    ("windows-1256", "cp1256"),
    ("windows-1257", "cp1257"),
    ("windows-1258", "cp1258"),
]

SCRIPTS = {
    "LATIN": 1,
    "GREEK": 2,
    "CYRILLIC": 3,
    "HEBREW": 4,
    "ARABIC": 5,
    "THAI": 6,
}

UNDEFINED = 0
LOWER = 1
UPPER = 2
CASELESS = 3
SYMBOL = 4
PUNCTUATION = 5

FINAL_FORM = 0x40
RARE = 0x80
PUNCTUATION_POINTS = {
    0x00A1, 0x00AB, 0x00BB, 0x00BF, 0x2013, 0x2014, 0x2018, 0x2019, 0x201A,
    0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x2039, 0x203A,
}
RARE_LETTERS = {0x00D0, 0x00F0, 0x00DE, 0x00FE, 0x0162, 0x0163}
FINAL_FORMS = {0x05DA, 0x05DD, 0x05DF, 0x05E3, 0x05E5, 0x03C2}

REPLACEMENT = 0xFFFD


def classify(code_point):
    if code_point == REPLACEMENT or code_point < 0xA0:
        return UNDEFINED
    if code_point in PUNCTUATION_POINTS:
        return PUNCTUATION
    character = chr(code_point)
    category = unicodedata.category(character)
    if category == "Ll":
        kind = LOWER
    elif category == "Lu":
        kind = UPPER
    elif category in ("Lo", "Mn", "Mc", "Lt"):
        kind = CASELESS
    else:
        return SYMBOL
    script = 0
    try:
        script = SCRIPTS.get(unicodedata.name(character).split()[0], 0)
    except ValueError:
        script = 0
    flags = FINAL_FORM if code_point in FINAL_FORMS else 0
    flags |= RARE if code_point in RARE_LETTERS else 0
    return kind | (script << 3) | flags


def decode_table(codec):
    table = []
    for value in range(0x80, 0x100):
        try:
            table.append(ord(bytes([value]).decode(codec)))
        except UnicodeDecodeError:
            table.append(value if codec == "cp1252" else REPLACEMENT)
    return table


def render():
    lines = [
        '#include "umbra/player/single_byte_encoding.h"',
        "",
        "#include <array>",
        "#include <span>",
        "",
        "namespace umbra::player::internal {",
        "namespace {",
        "",
        "constexpr std::array<SingleByteEncoding, %d> kEncodings = {{" % len(ENCODINGS),
    ]
    for name, codec in ENCODINGS:
        codecs.lookup(codec)
        table = decode_table(codec)
        points = ", ".join("0x%04x" % point for point in table)
        classes = ", ".join(str(classify(point)) for point in table)
        lines.append('    {.name = "%s",' % name)
        lines.append("     .code_points = {%s}," % points)
        lines.append("     .classes = {%s}}," % classes)
    lines += [
        "}};",
        "",
        "}",
        "",
        "std::span<const SingleByteEncoding> SingleByteEncodings() {",
        "  return kEncodings;",
        "}",
        "",
        "}",
        "",
    ]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True)
    parser.add_argument("--clang-format", default="clang-format")
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    formatted = subprocess.run(
        [arguments.clang_format, "--assume-filename=table.cc"],
        input=render(),
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    output = Path(arguments.output)
    if arguments.check:
        if not output.is_file() or output.read_text() != formatted:
            sys.stderr.write("%s is out of date\n" % output)
            return 1
        return 0
    output.write_text(formatted)
    return 0


if __name__ == "__main__":
    sys.exit(main())
