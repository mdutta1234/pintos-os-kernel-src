# Pintos Turbo OS: what is in this tree

This is the PKU Pintos starter code plus the changes below.  The full
specification, test plan and design are in the project document.

## Layout of the additions

| Path | What it is |
| --- | --- |
| `src/threads/`, `src/devices/timer.c` | Alarm clock, priority scheduling and donation, MLFQS, C++ support |
| `src/userprog/` | Process loading, `exec`/`wait`/exit, 13 system calls, `argstack.h`, SYSENTER fast path |
| `src/examples/bench-syscall.c` | Null-syscall benchmark: no call, `int $0x30`, `SYSENTER` |
| `src/turbo/` | Freestanding C++20 components: `spsc_ring.hpp`, `slab.hpp`, `stats.hpp`, `simd_copy.hpp` |
| `src/tests/threads/alarm-burst.*`, `priority-lock-fanout.*` | Extra kernel stress tests (S4, S2) |
| `tests/host/` | Host unit tests (U1 to U5, SIMD) and host micro-benchmarks |
| `scripts/` | `run_bench.py`, `compare_bench.py`, `bench_tools.py` and their tests |
| `results/` | One JSON file per benchmark run (empty until you run something) |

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
cd src/threads  && make clean && make check      # alarm, priority, mlfqs and the two new tests
cd src/userprog && make clean && make check      # argument passing, exec, wait, files, bad pointers
```

## Run the syscall benchmark

```bash
cd src/userprog && make && (cd ../examples && make) && cd build
python3 ../../../scripts/run_bench.py --runs 10 --out ../../../results
python3 ../../../scripts/compare_bench.py ../../../results/*.json
```

`compare_bench.py` prints PASS, FAIL or INCONCLUSIVE against the 20% p50
target in the specification.

## What has and has not been checked

- Host unit tests: pass (see the project document for the list).
- Kernel and user-program code: compiles; **never booted or run under `make check`**.
- `bench-syscall` and `SYSENTER`: compiles; **never run**.
- Turbo components inside the kernel: the headers compile with the kernel's C++ flags; they are not called by the kernel yet.
