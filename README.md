# Pintos Turbo OS

A self-study extension of [Pintos](http://pintos-os.org), a small 32-bit x86 teaching operating system. The goal was to learn how an OS fits together by building its major subsystems, to write as much of the kernel as practical in freestanding C++, and to back every performance claim with a measurement instead of an assertion.


## Status at a glance

| | |
| --- | --- |
| **Done and tested** | Scheduler (priority, donation, MLFQS), user programs and system calls, file system (buffer cache, indexed files, directories), virtual memory (paging, swap, `mmap`), `SYSENTER` fast path, slab pools and a telemetry ring inside the kernel, in-kernel and system-call benchmarks |
| **Test suites** | threads 29/29, user programs 80/80, file system 125/125, virtual memory 113/113 (QEMU) |
| **Measured** | `SYSENTER` about 22% lower p50 than `int 0x30`; slab pool about 89–90% lower p50 than `malloc`; telemetry costs about 27% on a null system call when enabled |
| **Not done yet** | See [Not done yet](#not-done-yet): no real-hardware measurements, no dashboard, and several planned Turbo modes are unwritten |

Everything below was measured by running it, in an emulator, in the Pintos Docker image. Nothing has been run on real hardware.

## What is in this repository

| Area | What was built |
| --- | --- |
| **Threads** | Alarm clock without busy waiting; priority scheduling with nested priority donation; MLFQS scheduler in 17.14 fixed-point arithmetic |
| **User programs** | ELF loading, argument passing, `exec`/`wait`/`exit`, file and directory system calls, user-pointer validation, write protection of running executables |
| **Fast system calls** | A `SYSENTER` entry path next to the classic `int 0x30`, with a benchmark comparing the two |
| **File system** | Write-back buffer cache (64 sectors, clock eviction, background flusher); indexed growable files (direct, indirect, doubly-indirect; about 8.1 MB maximum; sparse files); hierarchical directories with `.` and `..`, path resolution and per-thread working directories |
| **Virtual memory** | Demand paging with a supplemental page table, frame table with clock eviction, swap on its own partition, stack growth, memory-mapped files |
| **C++ in the kernel** | Freestanding C++14 (no exceptions, RTTI or runtime) alongside C |
| **Slab pools** | Fixed-size object pools carved from the kernel pool for open-file records and VM page records, with a `malloc` fallback when full |
| **Telemetry** | A single-producer single-consumer event ring in the kernel. Boot with `-telemetry` for a summary at shutdown or `-telemetry=json` for one JSON line with a per-second series |
| **Tooling** | Host unit tests under AddressSanitizer, UBSan and ThreadSanitizer (including the real file-system C sources compiled against shims); benchmark runners and comparison scripts; an in-kernel pool-versus-`malloc` benchmark (`-kbench`) |

## Results

All numbers come from the Pintos Docker image under QEMU's software emulation (no KVM). Each performance hypothesis was written down before measuring.

### Kernel test suites

| Suite | Result |
| --- | --- |
| `src/threads` | 29 of 29 pass |
| `src/userprog` | 80 of 80 pass |
| `src/filesys` | 125 of 125 pass |
| `src/vm` | 113 of 113 pass |

The suites are the standard Pintos tests plus two added here (`alarm-burst`, `priority-lock-fanout`). They overlap (the VM build re-runs the user-program and file-system base tests), so the counts should not be added. `mlfqs-recent-1` is timing-sensitive: in one session it failed on five consecutive full runs while passing alone and on every later run, which I attribute to host load, not the kernel.

### System call latency: `SYSENTER` vs `int 0x30`

Hypothesis: median p50 at least 20% lower. Cycle counter, after warm-up, 10 runs of 10,000 samples.

| Statistic | Result |
| --- | --- |
| p50 gap, median of 10 runs | **22.4% lower** (23.2% after subtracting the empty-harness cost) |
| p50 gap, per-run range | 15.5% to 30.7% (9 of 10 runs at 20% or better) |
| p90 / p99 gap, median | 25.1% / 34.0% |

The margin over the target is about two percentage points, and it is an emulator, not silicon.

### Slab pool vs `malloc` (in the kernel)

Hypothesis: pool p50 at least 20% lower than `malloc` on a warm heap. 10 runs of 201 batches of 64 operations, 48-byte objects.

| Pattern | Pool p50 (ticks/op) | `malloc` p50 | Pool's improvement |
| --- | --- | --- | --- |
| alloc then free | 1360 | 11943 | **88.8% lower** (per-run range 87.8% to 89.3%) |
| alloc 64, then free 64 | 1154.5 | 11397 | **90.0% lower** (per-run range 88.9% to 91.1%) |

What this does and does not say: the kernel is built with `-O0` and assertions on, so absolute costs are inflated and only the ratio means anything. The pool is for fixed-size objects and disables interrupts instead of taking a lock, which is correct on one processor only; it is not a replacement for `malloc`. This measures the allocator alone. I did not measure the effect on a whole workload, and for the VM stress test it would be small. An earlier version of this benchmark overstated the gap (about 85 times) because it measured `malloc` on an empty heap, where Pintos creates and frees a page for every call; that flaw was found and fixed, and the empty-heap case is now reported separately.

### Telemetry cost

Hypothesis: at most 25% overhead on a null system call with `-telemetry` on. 10 runs each, off and on back to back.

| | Off | On |
| --- | --- | --- |
| `sysenter` p50, median (ticks) | 3289 | 4168 |

Measured overhead **26.7%** (the two sets of runs do not overlap). **The target was missed** by under two points. I have not tried to reduce it yet. The cost of the disabled flag check compared with a kernel without telemetry has not been measured.

The telemetry counts were cross-checked against independent counters on a VM stress test: 2586 page faults match the kernel's own counter, and 2205 dirty evictions times 8 sectors per swap slot equals the 17,640 swap sectors written.

### Bugs found by running it

- `load()` read the executable without holding the file-system lock, a latent race that only the VM build's timing exposed. Found by instrumenting the failing `open`.
- The MLFQS timer tick did too much work per tick and missed a deadline under emulation.
- `alarm-burst` chose its wake tick before creating its threads, which is unreliable on a slow simulator.
- The first benchmark runner could not have worked (it copied the program to a disk that Pintos deleted before the run).
- A host test leaked a directory handle; found with LeakSanitizer.

## Not done yet

This project is unfinished. These are known gaps, not future-proofing:

- **No real-hardware measurements.** Every performance number is from an emulator. The `SYSENTER` margin over its target is only about two points and may not survive a change of machine.
- **No dashboard.** The kernel emits telemetry JSON and the scripts save benchmark JSON, but nothing displays them.
- **Telemetry overhead target missed** (27% against a 25% target) and not yet optimised.
- **Unmeasured:** the cost of the disabled telemetry flag against the old kernel, and the effect of the pools on a whole workload.
- **Components not wired in:** `simd_copy.hpp` is not used by the kernel, the ring buffer is used for telemetry only (and relies on the single processor), and pools exist for only two object types.
- **Other Turbo modes not written:** ring-based I/O, kernel-bypass networking, a tickless core, huge pages.
- **Missing OS features:** shell with pipes and redirection, journaling, SMP, networking.
- **Missing testing:** more stress tests, a system-call fuzzer, equivalence tests between the standard and turbo paths.
- **Known limitations:** the file system is not crash-safe (write-back cache, no journal); swap exhaustion panics the kernel; one global VM lock and one global file-system lock; uniprocessor only.

## Build and run

Everything runs in the Pintos Docker image (`pkuflyingpig/pintos`).

```bash
# from the repo root, on the host
docker run -it --rm --mount type=bind,source=$(pwd),target=/home/PKUOS/pintos pkuflyingpig/pintos bash

# inside the container
cd pintos/src/threads  && make clean && make check SIMULATOR=--qemu    # 29 tests
cd pintos/src/userprog && make clean && make check SIMULATOR=--qemu    # 80 tests
cd pintos/src/filesys  && make clean && make check SIMULATOR=--qemu    # 125 tests
cd pintos/src/vm       && make clean && make check SIMULATOR=--qemu    # 113 tests
```

Use `--qemu`: the default simulator (Bochs) is slow enough to fail the timing-based tests for reasons unrelated to the kernel.

Host unit tests (no Pintos needed):

```bash
cd tests/host
make test      # all suites under AddressSanitizer + UBSan
make tsan      # ring buffer and slab under ThreadSanitizer
make pytest    # benchmark and telemetry tools
```

The benchmarks, the kernel options (`-telemetry`, `-telemetry=json`, `-kbench`) and how to reproduce each measurement are described in [`TURBO.md`](./TURBO.md).

## Design notes

- **Lock order.** The VM lock is always taken before the file-system lock. The program loader releases the file-system lock before it sets up the stack, because stack setup takes the VM lock.
- **User memory in system calls.** Strings are copied into a kernel page before the file-system lock is taken, so a bad pointer can never kill a process that is holding a lock. Reads and writes go one page at a time with the page pinned so it cannot be evicted mid-copy.
- **Eviction.** Clock algorithm over the frame table using the hardware accessed bit. A dirty private page goes to swap; a clean one is dropped and re-read; a dirty mapped-file page is written back to its file.
- **Pure logic in headers.** Fixed point, argument-stack building, the clock policy, the stack-growth rule and the statistics code are header-only and tested on the host, separately from the kernel.
- **Kernel C++ flags.** `-std=c++14 -msoft-float -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics` (the toolchain in the image is GCC 6.2).

## How this was built

I set the goals and design, and did AI assisted developement (Claude) to write the code. I ran every build and test in the Pintos container, read the failures, and decided what to fix next. The assistant could only compile-check kernel code in its own sandbox, so every kernel result above comes from my runs. The Pintos skeleton and its standard test suites are not mine; see below.

## Credits and licence

Built on the [PKU-OS Pintos](https://github.com/PKU-OS/pintos) skeleton, which is adapted from the Stanford Pintos by Ben Pfaff and others and from material by Ryan Huang (JHU). The original licence is in [LICENSE](./LICENSE) and applies to the upstream code. Pintos assignments are used in university courses, and its authors ask that solutions not be published; if that matters to you, read the notes in the upstream README below before reusing anything here.

---

# Upstream README

This repo contains skeleton code for undergraduate Operating System course honor track at Peking University.

[Pintos](http://pintos-os.org) is a teaching operating system for 32-bit x86, challenging but not overwhelming, small but realistic enough to understand OS in depth (it can run on x86 machine and simulators including QEMU, Bochs and VMWare Player!). The main source code, documentation and assignments are developed by Ben Pfaff and others from Stanford (refer to its [LICENSE](./LICENSE)).

## Acknowledgement
This source code is adapted from professor ([Ryan Huang](huang@cs.jhu.edu)) at JHU, who also taught a similar undergraduate OS course. He made some changes to the original Pintos labs (add lab0 and fix some bugs for MacOS). For students in PKU, please download the release version skeleton code by `git clone git@github.com:PKU-OS/pintos.git`.