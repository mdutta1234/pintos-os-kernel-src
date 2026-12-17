import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench_tools import ParseError, check_run_sane, compare, parse_bench_output  # noqa: E402

SAMPLE = """\
Pintos booting with 3,968 kB RAM...
Boot complete.
Hello from C++: 49
Executing 'bench-syscall 10000':
bench-syscall: 10000 samples, TSC ticks, warm-up 1000
none      min 20  p50 22  p90 24  p99 40  p99.9 90  max 500
int0x30   min 900  p50 950  p90 990  p99 1200  p99.9 2000  max 9000
sysenter  min 500  p50 540  p90 600  p99 800  p99.9 1500  max 7000
bench-syscall: exit(0)
"""


def make_run(base_p50, cand_p50):
    row = lambda p50: {"min": p50 - 5, "p50": p50, "p90": p50 + 5, "p99": p50 + 10, "p99.9": p50 + 20, "max": p50 + 50}
    return {"modes": {"none": row(22), "int0x30": row(base_p50), "sysenter": row(cand_p50)}}


class ParseTests(unittest.TestCase):
    def test_parses_all_rows_and_header(self):
        r = parse_bench_output(SAMPLE)
        self.assertEqual(r["samples"], 10000)
        self.assertEqual(r["warmup"], 1000)
        self.assertEqual(set(r["modes"]), {"none", "int0x30", "sysenter"})
        self.assertEqual(r["modes"]["int0x30"]["p99.9"], 2000)
        self.assertEqual(r["unsupported"], [])

    def test_unsupported_sysenter(self):
        text = SAMPLE.split("sysenter")[0] + "sysenter  not supported by this CPU/emulator\n"
        r = parse_bench_output(text)
        self.assertEqual(r["unsupported"], ["sysenter"])
        self.assertNotIn("sysenter", r["modes"])

    def test_missing_header_or_rows_raise(self):
        with self.assertRaises(ParseError):
            parse_bench_output("Kernel panic")
        with self.assertRaises(ParseError):
            parse_bench_output("bench-syscall: 100 samples, TSC ticks, warm-up 1000\n")

    def test_sanity_flags_disordered_percentiles(self):
        r = parse_bench_output(SAMPLE)
        self.assertEqual(check_run_sane(r), [])
        r["modes"]["sysenter"]["p90"] = 1
        self.assertTrue(check_run_sane(r))

    def test_sanity_flags_int_not_above_empty(self):
        r = parse_bench_output(SAMPLE)
        r["modes"]["int0x30"] = dict(r["modes"]["none"])
        self.assertTrue(any("empty-harness" in p for p in check_run_sane(r)))


class CompareTests(unittest.TestCase):
    def test_pass_when_every_run_meets_target(self):
        runs = [make_run(1000, 700 + i) for i in range(10)]   # 29-30% better
        out = compare(runs)
        self.assertEqual(out["verdict"], "PASS")
        self.assertAlmostEqual(out["improvement_pct_median"], 29.55, places=1)

    def test_fail_when_median_below_target(self):
        runs = [make_run(1000, 950) for _ in range(10)]        # 5% better
        self.assertEqual(compare(runs)["verdict"], "FAIL")

    def test_inconclusive_with_too_few_runs(self):
        out = compare([make_run(1000, 500) for _ in range(3)])
        self.assertEqual(out["verdict"], "INCONCLUSIVE")
        self.assertIn("at least 10", out["reason"])

    def test_inconclusive_when_runs_disagree(self):
        runs = [make_run(1000, 700)] * 9 + [make_run(1000, 950)]
        self.assertEqual(compare(runs)["verdict"], "INCONCLUSIVE")

    def test_inconclusive_when_candidate_missing(self):
        runs = [{"modes": {"int0x30": make_run(1000, 1)["modes"]["int0x30"]}}] * 10
        out = compare(runs)
        self.assertEqual(out["verdict"], "INCONCLUSIVE")
        self.assertEqual(out["runs_used"], 0)

    def test_slower_candidate_is_a_fail(self):
        runs = [make_run(1000, 1200) for _ in range(10)]
        out = compare(runs)
        self.assertEqual(out["verdict"], "FAIL")
        self.assertLess(out["improvement_pct_median"], 0)


if __name__ == "__main__":
    unittest.main()
