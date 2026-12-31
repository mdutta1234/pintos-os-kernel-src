#!/usr/bin/env python3
"""Runs the kernel self-benchmark (-kbench) several times and compares pool vs malloc.

Run inside the Pintos container from src/threads (after `make`):

    python3 ../../scripts/run_kbench.py --runs 10 --out ../../results/kbench

Or parse output you already captured:

    python3 scripts/run_kbench.py --from-file captured.txt --out results/kbench

Hypothesis (written before measuring): the slab pool's p50 per operation is at
least 20% below malloc's, for both the alloc/free cycle and the burst pattern,
with malloc measured on a warm heap.  The *_cold rows (empty heap, where malloc
creates and frees a page each time) are printed as extra information and do not
affect the exit status.
Exit status: 0 both patterns pass, 1 a pattern fails, 2 inconclusive.
"""
import argparse
import datetime
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench_tools import compare  # noqa: E402
from kbench_tools import COLD_PATTERNS, PATTERNS, check_kbench_sane, parse_kbench_output  # noqa: E402

CMD = ["pintos", "--qemu", "--", "-q", "-kbench"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runs", type=int, default=10)
    ap.add_argument("--out", default="results/kbench")
    ap.add_argument("--target", type=float, default=20.0, help="required p50 improvement, percent")
    ap.add_argument("--from-file")
    args = ap.parse_args()

    outputs = []
    if args.from_file:
        with open(args.from_file) as f:
            outputs.append(f.read())
    else:
        for i in range(args.runs):
            print(f"run {i + 1}/{args.runs}", flush=True)
            outputs.append(subprocess.run(CMD, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                          stdin=subprocess.DEVNULL, universal_newlines=True,
                                          timeout=900).stdout)

    os.makedirs(args.out, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    runs = []
    for i, text in enumerate(outputs):
        run = parse_kbench_output(text)
        problems = check_kbench_sane(run)
        run["problems"] = problems
        if problems:
            print(f"run {i + 1}: UNTRUSTWORTHY: {'; '.join(problems)}")
        else:
            runs.append(run)
        with open(os.path.join(args.out, f"kbench-{stamp}-{i + 1:02d}.json"), "w") as f:
            json.dump(run, f, indent=2)

    worst = 0
    for base, cand in PATTERNS:
        result = compare(runs, baseline=base, candidate=cand, min_improvement_pct=args.target,
                         min_runs=1 if args.from_file else 10)
        print(json.dumps(result, indent=2))
        worst = max(worst, {"PASS": 0, "FAIL": 1}.get(result["verdict"], 2))
    print("--- extra information: malloc on an empty heap (not part of the verdict) ---")
    for base, cand in COLD_PATTERNS:
        result = compare(runs, baseline=base, candidate=cand, min_improvement_pct=args.target,
                         min_runs=1 if args.from_file else 10)
        print(json.dumps(result, indent=2))
    return worst


if __name__ == "__main__":
    sys.exit(main())
