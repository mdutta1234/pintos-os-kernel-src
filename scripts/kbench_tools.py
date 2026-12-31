"""Parsing and checking the kernel self-benchmark (boot option -kbench).

The kernel prints

    kbench: 201 batches of 64 ops, TSC ticks per op, object size 48
    kbench empty         p50 12 p90 13 p99 20 min 11 max 40
    kbench pool_cycle    p50 300 p90 320 ...
    kbench malloc_cycle  p50 500 ...
    kbench pool_burst    ...
    kbench malloc_burst  ...

parse_kbench_output() returns {"batches", "ops", "modes": {name: {...}}} so
that bench_tools.compare() can be used on the result directly:

    compare(runs, baseline="malloc_cycle", candidate="pool_cycle")
"""
import re

_HEADER = re.compile(r"kbench:\s*(\d+)\s+batches of\s+(\d+)\s+ops")
_ROW = re.compile(
    r"^kbench\s+(?P<name>\S+)\s+p50\s+(?P<p50>\d+)\s+p90\s+(?P<p90>\d+)\s+p99\s+(?P<p99>\d+)"
    r"\s+min\s+(?P<min>\d+)\s+max\s+(?P<max>\d+)\s*$"
)
PATTERNS = (("malloc_cycle", "pool_cycle"), ("malloc_burst", "pool_burst"))


class KbenchParseError(ValueError):
    pass


def parse_kbench_output(text):
    batches = ops = None
    modes = {}
    for raw in text.splitlines():
        line = raw.strip()
        m = _HEADER.search(line)
        if m:
            batches, ops = int(m.group(1)), int(m.group(2))
            continue
        m = _ROW.match(line)
        if m:
            modes[m.group("name")] = {k: int(m.group(k)) for k in ("min", "p50", "p90", "p99", "max")}
    if batches is None:
        raise KbenchParseError("no 'kbench:' header found in output")
    missing = [n for pair in PATTERNS for n in pair if n not in modes]
    if missing:
        raise KbenchParseError("missing rows: " + ", ".join(missing))
    return {"batches": batches, "ops": ops, "modes": modes}


def check_kbench_sane(run):
    problems = []
    for name, row in run["modes"].items():
        vals = [row[k] for k in ("min", "p50", "p90", "p99", "max")]
        if vals != sorted(vals):
            problems.append(f"{name}: percentiles are not in increasing order")
    return problems
