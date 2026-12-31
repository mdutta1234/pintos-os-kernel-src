#!/usr/bin/env python3
"""Pulls the telemetry JSON line out of Pintos output (kernel option -telemetry=json).

    pintos ... -- -q -telemetry=json run NAME < /dev/null | python3 scripts/tele_extract.py
    python3 scripts/tele_extract.py captured.txt --out telemetry.json

Exit status: 0 ok, 1 no telemetry line, 2 the line is not valid telemetry.
"""
import argparse
import json
import sys

MARK = "TELEMETRY_JSON "
REQUIRED = ("schema", "ticks", "events", "ring_overflows", "syscalls", "pools", "series")


def extract(text):
    """Returns the parsed object from the last telemetry line in TEXT, or None."""
    found = None
    for line in text.splitlines():
        if line.startswith(MARK):
            found = line[len(MARK):]
    if found is None:
        return None
    data = json.loads(found)
    missing = [k for k in REQUIRED if k not in data]
    if missing:
        raise ValueError("telemetry line lacks: " + ", ".join(missing))
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file", nargs="?", help="captured output (default: standard input)")
    ap.add_argument("--out", help="write the JSON here instead of standard output")
    args = ap.parse_args()
    text = open(args.file).read() if args.file else sys.stdin.read()
    try:
        data = extract(text)
    except ValueError as e:  # includes json.JSONDecodeError
        print(f"invalid telemetry line: {e}", file=sys.stderr)
        return 2
    if data is None:
        print("no telemetry line found (did you boot with -telemetry=json?)", file=sys.stderr)
        return 1
    rendered = json.dumps(data, indent=2)
    if args.out:
        with open(args.out, "w") as f:
            f.write(rendered + "\n")
    else:
        print(rendered)
    return 0


if __name__ == "__main__":
    sys.exit(main())
