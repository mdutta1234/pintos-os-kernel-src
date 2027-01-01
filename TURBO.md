# Pintos Turbo OS: what is in this tree

This is the PKU Pintos starter code plus the changes below. The full specification, test plan and design are in the project document. Every number in this file was measured by running the code; anything not measured is listed under "Not done yet".

## Layout of the additions

| Path | What it is |
| --- | --- |
| `src/threads/`, `src/devices/timer.c` | Alarm clock, priority scheduling and donation, MLFQS, C++ support |
| `src/threads/kglue.{h,cpp}` | Kernel glue for the Turbo components: fixed-size object pools (slab) with a `malloc` fallback, and the telemetry event ring |
| `src/threads/kbench.cpp` | `-kbench` boot option: times the slab pool against `malloc` |
| `src/userprog/` | Process loading, `exec`/`wait`/exit, file and directory system calls, `mmap`/`munmap`, `argstack.h`, SYSENTER fast path |
| `src/filesys/` | Write-back buffer cache, indexed growable inodes, subdirectories, path resolution |
| `src/vm/` | Demand paging, stack growth, clock eviction, swap, memory-mapped files |
| `src/examples/bench-syscall.c` | Null-syscall benchmark: no call, `int $0x30`, `SYSENTER` |
| `src/turbo/` | Freestanding C++ components: `spsc_ring.hpp`, `slab.hpp`, `stats.hpp`, `simd_copy.hpp` |
| `src/tests/threads/alarm-burst.*`, `priority-lock-fanout.*` | Extra kernel stress tests |
| `tests/host/` | Host unit tests (including the real `inode.c`, `cache.c`, `directory.c` and `kglue.cpp` compiled against shims) |
| `scripts/` | Benchmark runner and comparison tools, telemetry extractor, and their tests |
| `results/` | Benchmark runs (`bench-syscall` runs, `telemetry-off/`, `telemetry-on/`, `kbench/`) |

## Run the host tests (no Pintos needed)

```bash
cd tests/host
make test      # all suites under AddressSanitizer + UBSan
make tsan      # ring buffer and slab under ThreadSanitizer
make pytest    # benchmark, kbench and telemetry tools
```

## Run the kernel tests (inside the Pintos container)

```bash
cd src/threads  && make clean && make check SIMULATOR=--qemu   # alarm, priority, mlfqs, two extra tests
cd src/userprog && make clean && make check SIMULATOR=--qemu   # arguments, exec, wait, files, bad pointers
cd src/filesys  && make clean && make check SIMULATOR=--qemu   # cache, growth, directories, persistence
cd src/vm       && make clean && make check SIMULATOR=--qemu   # paging, stack growth, swap, mmap
```

Use `--qemu`; the default simulator (Bochs) is slow enough to fail the timing-based tests for reasons unrelated to the kernel. Run `pintos` itself from `src/<dir>` (not from `build/`) with `< /dev/null` when redirecting output.

## Kernel options added

| Option | Effect |
| --- | --- |
| `-telemetry` | Counts system calls (per number), page faults, evictions, exec and exit; prints a summary and the pool statistics at shutdown |
| `-telemetry=json` | Same data as one `TELEMETRY_JSON {...}` line, including a per-second series |
| `-kbench` | At boot, times the slab pool against `malloc` and prints the results |

Without these options nothing is printed and the only cost is one flag check in the hot paths.

```bash
# from src/vm, inside the container
pintos --qemu --filesys-size=2 --swap-size=4 -p build/tests/vm/page-linear -a page-linear \
    -- -q -f -telemetry=json run page-linear < /dev/null | python3 ../../scripts/tele_extract.py

# from src/threads
pintos --qemu -- -q -kbench < /dev/null
python3 ../../scripts/run_kbench.py --runs 10 --out ../../results/kbench
```

## Run the syscall benchmark

From `src/userprog` inside the container, after `make` there and in `src/examples`:

```bash
python3 ../../scripts/run_bench.py --runs 10 --out ../../results
python3 ../../scripts/compare_bench.py ../../results/*.json

# cost of a kernel option: one set without it, one with it, back to back
python3 ../../scripts/run_bench.py --runs 10 --out ../../results/telemetry-off --label telemetry-off
python3 ../../scripts/run_bench.py --runs 10 --out ../../results/telemetry-on --label telemetry-on --kernel-args=-telemetry
python3 ../../scripts/compare_overhead.py --base ../../results/telemetry-off/*.json \
    --test ../../results/telemetry-on/*.json --max-overhead 25
```

## What has and has not been checked

### Kernel test suites (QEMU, Pintos container)

| Suite | Result |
| --- | --- |
| `src/threads` | 29 of 29 pass |
| `src/userprog` | 80 of 80 pass |
| `src/filesys` | 125 of 125 pass |
| `src/vm` | 113 of 113 pass |

The suites overlap (the VM build re-runs the user-program and file-system base tests), so the counts should not be added. They were last run after the telemetry and pool changes. `mlfqs-recent-1` is timing-sensitive: once, in one session, it failed in the full threads suite on five runs in a row, while passing alone and on every later full run. It is treated as a host-load timing flake, not a kernel bug.

Host unit tests (AddressSanitizer and UBSan; ring buffer and slab also under ThreadSanitizer) pass, as do the 29 Python tool tests.

### Syscall benchmark: `SYSENTER` vs `int $0x30`

Measured under QEMU with software emulation (no KVM), 10 runs of 10,000 samples after warm-up. The hypothesis, written before measuring, was a p50 at least 20% lower.

| Statistic | Result |
| --- | --- |
| p50, median gap over 10 runs | 22.4% lower (23.2% after subtracting the empty-harness cost) |
| p50, per-run range | 15.5% to 30.7%; 9 of 10 runs at 20% or better |
| p90, median gap | 25.1% |
| p99, median gap | 34.0% |

Caveats: emulated, not real hardware; the margin over 20% is about two points. Quote it as "median 22% lower p50 over 10 runs under QEMU, range 16% to 31%".

### Slab pool vs `malloc` (in-kernel, `-kbench`)

Measured under QEMU, 10 runs of 201 batches of 64 operations each, 48-byte objects, `malloc` measured on a warm heap (pages kept alive). The hypothesis was a p50 at least 20% lower.

| Pattern | Pool p50 (ticks/op) | `malloc` p50 | Pool's improvement |
| --- | --- | --- | --- |
| alloc then free | 1360 (range 1207 to 1411) | 11943 (range 11100 to 12636) | 88.8% lower (per-run range 87.8% to 89.3%) |
| alloc 64, then free 64 | 1154.5 (range 1047 to 1273) | 11397 (range 10252 to 12017) | 90.0% lower (per-run range 88.9% to 91.1%) |

Caveats: emulated; the kernel is built at `-O0` with assertions on, so absolute costs are inflated (quote the ratio); the pool is for fixed-size objects and serialises by disabling interrupts, which is correct on one processor only and is not a replacement for `malloc`. This measures the allocator alone: the effect on a whole workload was **not** measured, and for the VM stress test it would be small (about 518 page-record allocations in about 589 ticks).

An earlier version of this benchmark measured `malloc` on an empty heap, where Pintos creates and frees a whole page for every allocation, and produced ratios near 85 times. That was a flaw in the benchmark, not a result; it was corrected, and the empty-heap rows are now reported separately as extra information.

### Telemetry cost

Measured under QEMU, 10 runs each, `sysenter` p50 of the null-syscall benchmark, telemetry off and on back to back.

| | Telemetry off | Telemetry on |
| --- | --- | --- |
| p50, median of 10 runs (ticks) | 3289 | 4168 |
| range | 3173 to 3532 | 3984 to 4520 |

Overhead with `-telemetry`: **26.7%** (the runs do not overlap). The target, set before measuring, was at most 25%, so it was **missed by under two points**. Absolute ticks differ between sessions (the emulator speed changed), so only the off/on pair is comparable. The cost of the disabled flag check compared with a kernel without telemetry has not been measured.

### Telemetry consistency check

For the `page-linear` VM stress test, the independent counters agree: 2586 page faults in telemetry and in the kernel's own counter; 2205 dirty evictions times 8 sectors per swap slot equals the 17,640 swap sectors written; the 7 `write` calls match the 7 lines the program prints.

### Bugs found by running it

- `load()` read the executable without holding `filesys_lock`, a latent race that only the VM build's timing exposed (two concurrency tests failed). Found by instrumenting the failing `open`.
- The MLFQS timer tick did too much work per tick and missed a deadline under emulation.
- `alarm-burst` chose its wake tick before creating its threads, which is unreliable on a slow simulator.
- `run_bench.py` copied the benchmark in one `pintos` call and ran it in another; Pintos deletes its temporary disk in between, so it could not have worked.
- A host test left a directory open (found by LeakSanitizer with stack scanning off).

## Not done yet

- Real-hardware benchmark runs (everything above is emulated).
- The web dashboard: the telemetry JSON and benchmark JSON exist, but nothing reads them yet.
- The telemetry overhead target (25%) was missed and has not been optimised. A likely cause is a redundant interrupt disable in the event path; this is unconfirmed.
- Cost of the disabled telemetry flag compared with the pre-telemetry kernel; whole-workload effect of the pools.
- Not used by the kernel: `simd_copy.hpp`. The ring buffer is used for telemetry only, and on one processor (producers are serialised by disabling interrupts).
- Pools exist for two object types (open files, VM pages) only.
- Other Turbo modes: ring-based I/O, kernel-bypass networking, tickless core, huge pages.
- Shell with pipes and redirection, journaling, SMP, networking.
- More stress tests, a system-call fuzzer, and equivalence tests between the Standard and Turbo paths.
- The file system is not crash-safe (write-back cache, no journal); swap exhaustion panics the kernel; one global VM lock and one global file-system lock.