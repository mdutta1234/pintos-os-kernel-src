#!/usr/bin/env python3
"""Compares two sets of bench-syscall runs, for example telemetry off and on.

    python3 scripts/compare_overhead.py --base results/telemetry-off/*.json \\
        --test results/telemetry-on/*.json [--mode sysenter] [--max-overhead 5]

Hypothesis (written before measuring): the test set is at most --max-overhead
percent slower than the base set on the p50 of --mode.
Exit status: 0 within target, 1 over target, 2 inconclusive.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench_tools import load_runs, overhead  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", nargs="+", required=True)
    ap.add_argument("--test", nargs="+", required=True)
    ap.add_argument("--mode", default="sysenter")
    ap.add_argument("--max-overhead", type=float, default=5.0)
    ap.add_argument("--min-runs", type=int, default=10)
    args = ap.parse_args()
    result = overhead(load_runs(args.base), load_runs(args.test), mode=args.mode,
                      max_overhead_pct=args.max_overhead, min_runs=args.min_runs)
    print(json.dumps(result, indent=2))
    return {"WITHIN TARGET": 0, "OVER TARGET": 1}.get(result["verdict"], 2)


if __name__ == "__main__":
    sys.exit(main())
