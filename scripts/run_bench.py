#!/usr/bin/env python3
r"""Runs bench-syscall under Pintos several times and stores one JSON per run.

Usage (inside the Pintos container, from src/userprog, after `make` there and in
src/examples; the kernel is found as build/kernel.bin):

    python3 ../../scripts/run_bench.py --runs 10 --out ../../results

Or parse output you already captured:

    python3 scripts/run_bench.py --from-file captured.txt --out results

To measure the cost of a kernel option, run once without it and once with it:

    python3 ../../scripts/run_bench.py --runs 10 --out ../../results/telemetry-off --label telemetry-off
    python3 ../../scripts/run_bench.py --runs 10 --out ../../results/telemetry-on \
        --label telemetry-on --kernel-args=-telemetry
    python3 ../../scripts/compare_overhead.py --base ../../results/telemetry-off/*.json \
        --test ../../results/telemetry-on/*.json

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

DEFAULT_EXE = "../examples/bench-syscall"   # relative to src/userprog, where this is run


def run_cmd(samples, kernel_args=(), exe=DEFAULT_EXE):
    """One pintos invocation: copy the program to a fresh disk, format it, run it.

    Pintos deletes its temporary disk when it exits, so copying the program in
    one call and running it in another would find nothing.  kernel_args are
    extra kernel options such as -telemetry; they go before the action.
    """
    return ["pintos", "--qemu", "--filesys-size=2", "-p", exe, "-a", "bench-syscall",
            "--", "-q", "-f", *kernel_args, "run", f"bench-syscall {samples}"]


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
    ap.add_argument("--kernel-args", default="",
                    help="extra kernel options, written with an equals sign because they start with a dash: "
                         "--kernel-args=-telemetry (recorded in each result)")
    ap.add_argument("--exe", default=DEFAULT_EXE, help="path to the built bench-syscall program")
    ap.add_argument("--label", default="", help="added to the result file names, e.g. 'telemetry-on'")
    args = ap.parse_args()

    kernel_args = args.kernel_args.split()
    os.makedirs(args.out, exist_ok=True)
    env = environment()
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")

    outputs = []
    if args.from_file:
        with open(args.from_file) as f:
            outputs.append(f.read())
    else:
        for i in range(args.runs):
            print(f"run {i + 1}/{args.runs}", flush=True)
            outputs.append(subprocess.run(run_cmd(args.samples, kernel_args, args.exe), stdout=subprocess.PIPE,
                                          stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                          universal_newlines=True, timeout=1800).stdout)

    bad = 0
    for i, text in enumerate(outputs):
        run = parse_bench_output(text)
        run["environment"] = env
        run["kernel_args"] = kernel_args
        run["problems"] = check_run_sane(run)
        if run["problems"]:
            bad += 1
            print(f"run {i + 1}: UNTRUSTWORTHY: {'; '.join(run['problems'])}")
        prefix = "bench-syscall-" + (args.label + "-" if args.label else "")
        path = os.path.join(args.out, f"{prefix}{stamp}-{i + 1:02d}.json")
        with open(path, "w") as f:
            json.dump(run, f, indent=2)
        print("wrote", path)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
