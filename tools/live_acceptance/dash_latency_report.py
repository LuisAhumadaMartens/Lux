import argparse
import pathlib
import sys

import live_acceptance


def check_evidence(text):
    samples = live_acceptance.live_samples(live_acceptance.read_evidence(text))
    live_acceptance.check_dash_latency(samples)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Judge sampled LL-DASH latency readings, or print the fixture URL.")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("evidence", nargs="?", type=pathlib.Path)
    group.add_argument("--print-url", action="store_true",
                       help="print the URL of the livesim2 ltgt_5000 fixture")
    args = parser.parse_args(sys.argv[1:] if argv is None else argv)
    if args.print_url:
        print(live_acceptance.DASH_LOW_LATENCY_URL)
        return 0
    try:
        check_evidence(args.evidence.read_text(encoding="utf-8"))
    except (OSError, live_acceptance.CheckFailed) as failure:
        print(failure, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
