#!/usr/bin/env python3
"""Runs bench-syscall under Pintos several times and stores one JSON per run.

Usage (inside the Pintos container, from src/userprog/build):

    python3 ../../../scripts/run_bench.py --runs 10 --out ../../../results

Or parse output you already captured:

    python3 scripts/run_bench.py --from-file captured.txt --out results

Then check the result against the specification:

    python3 scripts/compare_bench.py results/*.json
"""
import argparse
import datetime
import json
import os
import platform
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench_tools import check_run_sane, parse_bench_output  # noqa: E402

PREPARE = ["pintos", "--qemu", "--filesys-size=2",
           "-p", "../../examples/bench-syscall", "-a", "bench-syscall", "--", "-f", "-q"]


def run_cmd(samples):
    return ["pintos", "--qemu", "--filesys-size=2", "--", "-q",
            "run", f"bench-syscall {samples}"]


def sh(cmd):
    try:
        return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL,
                              universal_newlines=True, timeout=600).stdout.strip()
    except Exception as e:  # tool missing or timed out
        return f"unavailable ({e.__class__.__name__})"


def environment():
    return {
        "date": datetime.datetime.now().isoformat(timespec="seconds"),
        "host": platform.platform(),
        "cpu_count": os.cpu_count(),
        "git_commit": sh(["git", "rev-parse", "HEAD"]),
        "qemu": sh(["qemu-system-i386", "--version"]).splitlines()[0:1],
        "kvm_available": os.path.exists("/dev/kvm"),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runs", type=int, default=10)
    ap.add_argument("--samples", type=int, default=10000)
    ap.add_argument("--out", default="results")
    ap.add_argument("--from-file", help="parse this captured output instead of running Pintos")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    env = environment()
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")

    outputs = []
    if args.from_file:
        with open(args.from_file) as f:
            outputs.append(f.read())
    else:
        subprocess.run(PREPARE, check=True, stdin=subprocess.DEVNULL)
        for i in range(args.runs):
            print(f"run {i + 1}/{args.runs}", flush=True)
            outputs.append(subprocess.run(run_cmd(args.samples), stdout=subprocess.PIPE,
                                          stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                          universal_newlines=True, timeout=1800).stdout)

    bad = 0
    for i, text in enumerate(outputs):
        run = parse_bench_output(text)
        run["environment"] = env
        run["problems"] = check_run_sane(run)
        if run["problems"]:
            bad += 1
            print(f"run {i + 1}: UNTRUSTWORTHY: {'; '.join(run['problems'])}")
        path = os.path.join(args.out, f"bench-syscall-{stamp}-{i + 1:02d}.json")
        with open(path, "w") as f:
            json.dump(run, f, indent=2)
        print("wrote", path)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
