import argparse
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


def result_errors(report: Path, required: list[str]) -> list[str]:
    cases = ET.parse(report).getroot().iter("testcase")
    by_name = {case.get("name"): case for case in cases}
    errors = []
    for name in required:
        case = by_name.get(name)
        if case is None:
            errors.append(f"{name}: missing from {report}")
        elif case.get("status") != "run" or any(
            case.find(tag) is not None for tag in ("failure", "error", "skipped")
        ):
            errors.append(f"{name}: did not pass in {report}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Require passing CTest JUnit results.")
    parser.add_argument("report", type=Path)
    parser.add_argument("tests", nargs="+")
    args = parser.parse_args()
    try:
        errors = result_errors(args.report, args.tests)
    except (OSError, ET.ParseError) as error:
        parser.exit(1, f"{args.report}: {error}\n")
    for error in errors:
        print(error, file=sys.stderr)
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main())
