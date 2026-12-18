# Pintos Turbo OS: what is in this tree

This is the PKU Pintos starter code plus the changes below.  The full
specification, test plan and design are in the project document.

## Layout of the additions

| Path | What it is |
| --- | --- |
| `src/threads/`, `src/devices/timer.c` | Alarm clock, priority scheduling and donation, MLFQS, C++ support |
| `src/userprog/` | Process loading, `exec`/`wait`/exit, file and directory system calls, `mmap`/`munmap`, `argstack.h`, SYSENTER fast path |
| `src/filesys/` | Write-back buffer cache, indexed growable inodes, subdirectories, path resolution |
| `src/vm/` | Demand paging, stack growth, clock eviction, swap, memory-mapped files |
| `src/examples/bench-syscall.c` | Null-syscall benchmark: no call, `int $0x30`, `SYSENTER` |
| `src/turbo/` | Freestanding C++20 components: `spsc_ring.hpp`, `slab.hpp`, `stats.hpp`, `simd_copy.hpp` |
| `src/tests/threads/alarm-burst.*`, `priority-lock-fanout.*` | Extra kernel stress tests (S4, S2) |
| `tests/host/` | Host unit tests (U1 to U5, SIMD) and host micro-benchmarks |
| `scripts/` | `run_bench.py`, `compare_bench.py`, `bench_tools.py` and their tests |
| `results/` | Benchmark runs (10 runs of 10k samples under QEMU) |

## Run the host tests (no Pintos needed)

```bash
cd tests/host
make test      # all suites under AddressSanitizer + UBSan
make tsan      # ring buffer and slab under ThreadSanitizer
make pytest    # benchmark parsing and comparison tools
make bench     # host micro-benchmarks (noisy; see the note in bench_host.cpp)
```

## Run the kernel tests (inside the Pintos container)

```bash
cd src/threads  && make clean && make check SIMULATOR=--qemu   # alarm, priority, mlfqs, two new tests
cd src/userprog && make clean && make check SIMULATOR=--qemu   # arguments, exec, wait, files, bad pointers
cd src/filesys  && make clean && make check SIMULATOR=--qemu   # cache, growth, directories, persistence
cd src/vm       && make clean && make check SIMULATOR=--qemu   # paging, stack growth, swap, mmap
```

## Run the syscall benchmark

```bash
cd src/userprog && make && (cd ../examples && make) && cd build   # run from src/userprog, output needs < /dev/null
python3 ../../../scripts/run_bench.py --runs 10 --out ../../../results
python3 ../../../scripts/compare_bench.py ../../../results/*.json
```

`compare_bench.py` prints PASS, FAIL or INCONCLUSIVE against the 20% p50
target in the specification.

Use `--qemu`: the default simulator (Bochs) is slow enough to fail the timing-based
tests (`alarm-burst`, `mlfqs-load-60`) for reasons that have nothing to do with the kernel.

## What has and has not been checked

Kernel test suites, run under QEMU in the Pintos container:

| Suite | Result |
| --- | --- |
| `src/threads` | 29 of 29 pass |
| `src/userprog` | 80 of 80 pass |
| `src/filesys` | 125 of 125 pass |
| `src/vm` | 113 of 113 pass (all 33 `tests/vm`, plus userprog and filesys base tests) |

Host unit tests (AddressSanitizer and UBSan; ring buffer and slab also under TSan) pass.

### Syscall benchmark: `SYSENTER` vs `int $0x30`

Measured under QEMU with TCG emulation (no KVM), 10 runs of 10,000 samples after warm-up.
The specification's target was a p50 at least 20% lower.

| Statistic | Result |
| --- | --- |
| p50, median gap over 10 runs | 22.4% lower (23.2% after subtracting the empty-harness cost) |
| p50, per-run range | 15.5% to 30.7%; 9 of 10 runs at 20% or better |
| p90, median gap | 25.1% |
| p99, median gap | 34.0% |
| Raw p50 medians (TSC ticks) | `int $0x30` 2113.5, `SYSENTER` 1682, no call 75 |

Caveats: this is an emulator, not hardware, and the margin over the 20% target is about two
points. It has **not** been measured on real hardware. Quote it as "median 22% lower p50
over 10 runs under QEMU emulation, range 16% to 31%".

### Bugs found by running it

- `load()` read the executable without holding `filesys_lock`, racing with other processes' file
  operations. It showed up only in the VM build, where lazy loading changes the timing.
- The MLFQS timer tick did too much work per tick and missed a deadline under emulation.
- `alarm-burst` chose its wake tick before creating its threads, which is unreliable on a slow simulator.

### Not done yet

- Real-hardware benchmark run.
- Turbo components (`spsc_ring`, `slab`, `simd_copy`) are not called by the kernel yet.
- Other Turbo modes (ring-based I/O, kernel-bypass networking, tickless core, huge pages).
- Shell with pipes, journaling, SMP, networking, telemetry and dashboard.