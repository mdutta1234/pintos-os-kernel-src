#!/usr/bin/env python3
"""Checks saved bench-syscall runs against the specification target.

    python3 scripts/compare_bench.py results/bench-syscall-*.json [--target 20]

Exit status: 0 PASS, 1 FAIL, 2 INCONCLUSIVE.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench_tools import compare, load_runs  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--target", type=float, default=20.0, help="required p50 improvement, percent")
    ap.add_argument("--min-runs", type=int, default=10)
    args = ap.parse_args()
    result = compare(load_runs(args.files), min_improvement_pct=args.target, min_runs=args.min_runs)
    print(json.dumps(result, indent=2))
    return {"PASS": 0, "FAIL": 1}.get(result["verdict"], 2)


if __name__ == "__main__":
    sys.exit(main())
