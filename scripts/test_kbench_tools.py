import json
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench_tools import compare  # noqa: E402
from kbench_tools import KbenchParseError, check_kbench_sane, parse_kbench_output  # noqa: E402
from tele_extract import extract  # noqa: E402

KBENCH = """\
Boot complete.
Hello from C++: 49
kbench: 201 batches of 64 ops, TSC ticks per op, object size 48
kbench empty         p50 12 p90 13 p99 20 min 11 max 40
kbench pool_cycle    p50 300 p90 320 p99 400 min 290 max 900
kbench malloc_cycle  p50 500 p90 540 p99 700 min 480 max 1500
kbench pool_burst    p50 310 p90 330 p99 410 min 300 max 950
kbench malloc_burst  p50 520 p90 560 p99 720 min 500 max 1600
kbench malloc_cycle_cold p50 9000 p90 9500 p99 12000 min 8800 max 20000
kbench malloc_burst_cold p50 2000 p90 2100 p99 3000 min 1900 max 5000
Powering off...
"""

TELE = ('TELEMETRY_JSON {"schema":1,"ticks":589,"events":{"syscall":8},"ring_overflows":0,'
        '"syscalls":{"1":1,"9":7},"pools":{"page":{"slab":340,"malloc":178,"capacity":340}},'
        '"series":[[1,2,3,4],[2,5,6,7]]}\n')


class KbenchTests(unittest.TestCase):
    def test_parses_rows(self):
        r = parse_kbench_output(KBENCH)
        self.assertEqual((r["batches"], r["ops"]), (201, 64))
        self.assertEqual(r["modes"]["pool_cycle"]["p50"], 300)
        self.assertEqual(r["modes"]["empty"]["max"], 40)
        self.assertEqual(check_kbench_sane(r), [])

    def test_cold_rows_are_parsed_but_not_required(self):
        r = parse_kbench_output(KBENCH)
        self.assertEqual(r["modes"]["malloc_cycle_cold"]["p50"], 9000)
        without = "\n".join(l for l in KBENCH.splitlines() if "_cold" not in l)
        self.assertNotIn("malloc_cycle_cold", parse_kbench_output(without)["modes"])

    def test_missing_header_or_rows(self):
        with self.assertRaises(KbenchParseError):
            parse_kbench_output("nothing here")
        with self.assertRaises(KbenchParseError):
            parse_kbench_output("kbench: 201 batches of 64 ops\nkbench empty p50 1 p90 1 p99 1 min 1 max 1\n")

    def test_flags_disordered_percentiles(self):
        r = parse_kbench_output(KBENCH)
        r["modes"]["pool_cycle"]["p90"] = 10
        self.assertTrue(check_kbench_sane(r))

    def test_compare_pool_against_malloc(self):
        runs = [parse_kbench_output(KBENCH)] * 10
        res = compare(runs, baseline="malloc_cycle", candidate="pool_cycle")
        self.assertEqual(res["verdict"], "PASS")
        self.assertAlmostEqual(res["improvement_pct_median"], 40.0)

    def test_slower_pool_is_a_fail(self):
        run = parse_kbench_output(KBENCH.replace("pool_cycle    p50 300", "pool_cycle    p50 600")
                                  .replace("p90 320 p99 400 min 290", "p90 620 p99 700 min 590"))
        res = compare([run] * 10, baseline="malloc_cycle", candidate="pool_cycle")
        self.assertEqual(res["verdict"], "FAIL")


class TeleExtractTests(unittest.TestCase):
    def test_extracts_the_json_line(self):
        d = extract("Boot complete.\n" + TELE + "Powering off...\n")
        self.assertEqual(d["syscalls"]["9"], 7)
        self.assertEqual(d["series"][1], [2, 5, 6, 7])

    def test_none_when_absent(self):
        self.assertIsNone(extract("no telemetry here\n"))

    def test_rejects_invalid_json_and_missing_keys(self):
        with self.assertRaises(ValueError):
            extract('TELEMETRY_JSON {"schema":1,\n')
        with self.assertRaises(ValueError):
            extract('TELEMETRY_JSON {"schema":1}\n')

    def test_command_line_exit_codes(self):
        tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tele_extract.py")
        with tempfile.TemporaryDirectory() as d:
            good, bad, out = (os.path.join(d, n) for n in ("good.txt", "bad.txt", "o.json"))
            open(good, "w").write(TELE)
            open(bad, "w").write("nothing\n")
            self.assertEqual(subprocess.call([sys.executable, tool, good, "--out", out]), 0)
            self.assertEqual(json.load(open(out))["ticks"], 589)
            self.assertEqual(subprocess.call([sys.executable, tool, bad], stderr=subprocess.DEVNULL), 1)


if __name__ == "__main__":
    unittest.main()
