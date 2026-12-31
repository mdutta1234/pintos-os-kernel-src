"""Parsing and comparing bench-syscall results.

The kernel-side program prints lines such as

    bench-syscall: 10000 samples, TSC ticks, warm-up 1000
    none      min 20  p50 22  p90 24  p99 40  p99.9 90  max 500
    int0x30   min 900 p50 950 p90 990 p99 1200 p99.9 2000 max 9000
    sysenter  min 500 p50 540 p90 600 p99 800 p99.9 1500 max 7000

(or `sysenter  not supported by this CPU/emulator`).  This module turns
that text into JSON-friendly dicts and checks results against the
specification in the project document.
"""
import json
import re
import statistics

FIELDS = ("min", "p50", "p90", "p99", "p99.9", "max")
_HEADER = re.compile(r"bench-syscall:\s*(\d+)\s+samples.*warm-up\s+(\d+)")
_ROW = re.compile(
    r"^(?P<mode>\S+)\s+min\s+(?P<min>\d+)\s+p50\s+(?P<p50>\d+)\s+p90\s+(?P<p90>\d+)"
    r"\s+p99\s+(?P<p99>\d+)\s+p99\.9\s+(?P<p999>\d+)\s+max\s+(?P<max>\d+)\s*$"
)
_UNSUPPORTED = re.compile(r"^(?P<mode>\S+)\s+not supported")


class ParseError(ValueError):
    pass


def parse_bench_output(text):
    """Returns {"samples", "warmup", "modes": {name: {field: int}}, "unsupported": [names]}.

    Lines that do not match (boot messages, QEMU noise) are ignored.
    Raises ParseError if the header or every result row is missing.
    """
    samples = warmup = None
    modes = {}
    unsupported = []
    for raw in text.splitlines():
        line = raw.strip()
        m = _HEADER.search(line)
        if m:
            samples, warmup = int(m.group(1)), int(m.group(2))
            continue
        m = _ROW.match(line)
        if m:
            modes[m.group("mode")] = {
                "min": int(m.group("min")), "p50": int(m.group("p50")),
                "p90": int(m.group("p90")), "p99": int(m.group("p99")),
                "p99.9": int(m.group("p999")), "max": int(m.group("max")),
            }
            continue
        m = _UNSUPPORTED.match(line)
        if m:
            unsupported.append(m.group("mode"))
    if samples is None:
        raise ParseError("no 'bench-syscall:' header found in output")
    if not modes:
        raise ParseError("no result rows found in output")
    return {"samples": samples, "warmup": warmup, "modes": modes, "unsupported": unsupported}


def check_run_sane(run):
    """Returns a list of problems that make a single run untrustworthy."""
    problems = []
    for name, row in run["modes"].items():
        vals = [row[f] for f in FIELDS]
        if vals != sorted(vals):
            problems.append(f"{name}: percentiles are not in increasing order")
    if "none" in run["modes"] and "int0x30" in run["modes"]:
        if run["modes"]["int0x30"]["p50"] <= run["modes"]["none"]["p50"]:
            problems.append("int0x30 p50 is not above the empty-harness p50")
    return problems


def compare(runs, baseline="int0x30", candidate="sysenter", min_improvement_pct=20.0,
            min_runs=10):
    """Compares CANDIDATE against BASELINE on p50 across runs.

    Overhead of the timing harness ("none" mode) is reported, not subtracted.
    Verdict:
      PASS          improvement >= threshold in every run and in the median
      FAIL          median improvement below the threshold
      INCONCLUSIVE  too few runs, a mode is missing, or runs disagree on the verdict
    """
    usable = [r for r in runs if baseline in r["modes"] and candidate in r["modes"]]
    out = {"baseline": baseline, "candidate": candidate, "threshold_pct": min_improvement_pct,
           "runs_total": len(runs), "runs_used": len(usable)}
    if not usable:
        out["verdict"] = "INCONCLUSIVE"
        out["reason"] = f"no run contains both '{baseline}' and '{candidate}'"
        return out
    base = [r["modes"][baseline]["p50"] for r in usable]
    cand = [r["modes"][candidate]["p50"] for r in usable]
    per_run = [(b - c) / b * 100.0 for b, c in zip(base, cand)]
    out.update({
        "baseline_p50_median": statistics.median(base), "baseline_p50_range": [min(base), max(base)],
        "candidate_p50_median": statistics.median(cand), "candidate_p50_range": [min(cand), max(cand)],
        "improvement_pct_median": statistics.median(per_run),
        "improvement_pct_range": [min(per_run), max(per_run)],
        "harness_overhead_p50_median": statistics.median(
            [r["modes"]["none"]["p50"] for r in usable if "none" in r["modes"]] or [None]
        ) if any("none" in r["modes"] for r in usable) else None,
    })
    if len(usable) < min_runs:
        out["verdict"] = "INCONCLUSIVE"
        out["reason"] = f"only {len(usable)} usable runs; the specification asks for at least {min_runs}"
    elif all(p >= min_improvement_pct for p in per_run):
        out["verdict"] = "PASS"
    elif out["improvement_pct_median"] < min_improvement_pct:
        out["verdict"] = "FAIL"
    else:
        out["verdict"] = "INCONCLUSIVE"
        out["reason"] = "median meets the target but some runs do not"
    return out


def load_runs(paths):
    runs = []
    for p in paths:
        with open(p) as f:
            runs.append(json.load(f))
    return runs


def overhead(base_runs, test_runs, mode="sysenter", max_overhead_pct=5.0, min_runs=10):
    """How much slower is TEST_RUNS than BASE_RUNS on the p50 of MODE?

    The two sets are independent (not paired), so the comparison is of the
    medians of the per-run p50 values.  `resolvable` says whether the two
    sets of runs are completely separated; if they overlap, the difference is
    smaller than the run-to-run noise and the median gap should not be trusted.

      WITHIN TARGET  median overhead <= max_overhead_pct
      OVER TARGET    median overhead above it
      INCONCLUSIVE   too few runs or the mode is missing
    """
    base = [r["modes"][mode]["p50"] for r in base_runs if mode in r["modes"]]
    test = [r["modes"][mode]["p50"] for r in test_runs if mode in r["modes"]]
    out = {"mode": mode, "max_overhead_pct": max_overhead_pct,
           "base_runs": len(base), "test_runs": len(test)}
    if not base or not test:
        out["verdict"] = "INCONCLUSIVE"
        out["reason"] = f"no run contains mode '{mode}' in one of the sets"
        return out
    mb, mt = statistics.median(base), statistics.median(test)
    out.update({
        "base_p50_median": mb, "base_p50_range": [min(base), max(base)],
        "test_p50_median": mt, "test_p50_range": [min(test), max(test)],
        "overhead_pct_median": (mt - mb) / mb * 100.0,
        "resolvable": min(test) > max(base) or max(test) < min(base),
    })
    if len(base) < min_runs or len(test) < min_runs:
        out["verdict"] = "INCONCLUSIVE"
        out["reason"] = f"need at least {min_runs} runs in each set"
    elif out["overhead_pct_median"] <= max_overhead_pct:
        out["verdict"] = "WITHIN TARGET"
    else:
        out["verdict"] = "OVER TARGET"
    return out
