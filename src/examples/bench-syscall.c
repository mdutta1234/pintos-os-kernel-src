/** bench-syscall.c

   Measures the round-trip cost of a null system call in TSC ticks,
   comparing the int $0x30 path (Standard) with the
   SYSENTER/SYSEXIT path (Turbo).

   Usage: bench-syscall [samples]     (default 10000, maximum 20000)

   TSC ticks are not nanoseconds: the counter runs at a fixed rate
   that is unrelated to the current CPU clock, and under QEMU's
   software emulation it is only a rough guide.  Compare the two
   modes with each other, not with other machines. */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <syscall.h>
#include <syscall-nr.h>

#define MAX_SAMPLES 20000
#define WARMUP 1000

static uint32_t samples[MAX_SAMPLES];

/** Reads the low 32 bits of the TSC after earlier instructions finish. */
static inline uint32_t
tsc (void)
{
  uint32_t lo, hi;
  asm volatile ("lfence\n\trdtsc" : "=a" (lo), "=d" (hi) : : "memory");
  return lo;
}

static int
nop_int (void)
{
  int r;
  asm volatile ("pushl %[n]; int $0x30; addl $4, %%esp"
                : "=a" (r) : [n] "i" (SYS_NOP) : "memory");
  return r;
}

/* ecx = user stack pointer, edx = resume address (see sysenter.S). */
static int
nop_fast (void)
{
  int r;
  asm volatile ("pushl %[n]\n\t"
                "movl %%esp, %%ecx\n\t"
                "movl $1f, %%edx\n\t"
                "sysenter\n"
                "1:\taddl $4, %%esp"
                : "=a" (r) : [n] "i" (SYS_NOP) : "ecx", "edx", "memory");
  return r;
}

static int
sys_info (void)
{
  int r;
  asm volatile ("pushl %[n]; int $0x30; addl $4, %%esp"
                : "=a" (r) : [n] "i" (SYS_INFO) : "memory");
  return r;
}

static int
nop_none (void)
{
  asm volatile ("" ::: "memory");
  return 0;
}

static int
cmp_u32 (const void *a, const void *b)
{
  uint32_t x = *(const uint32_t *) a, y = *(const uint32_t *) b;
  return x < y ? -1 : x > y;
}

static uint32_t
pct (int n, int per_mille)
{
  int i = (int) ((long long) n * per_mille / 1000);
  return samples[i >= n ? n - 1 : i];
}

static void
run (const char *label, int (*fn) (void), int n)
{
  int i;

  for (i = 0; i < WARMUP; i++)
    fn ();
  for (i = 0; i < n; i++)
    {
      uint32_t t0 = tsc ();
      fn ();
      uint32_t t1 = tsc ();
      samples[i] = t1 - t0;
    }
  qsort (samples, n, sizeof samples[0], cmp_u32);
  printf ("%-9s min %u  p50 %u  p90 %u  p99 %u  p99.9 %u  max %u\n",
          label, samples[0], pct (n, 500), pct (n, 900), pct (n, 990),
          pct (n, 999), samples[n - 1]);
}

int
main (int argc, char *argv[])
{
  int n = argc > 1 ? atoi (argv[1]) : 10000;

  if (n < 100)
    n = 100;
  if (n > MAX_SAMPLES)
    n = MAX_SAMPLES;

  printf ("bench-syscall: %d samples, TSC ticks, warm-up %d\n", n, WARMUP);
  run ("none", nop_none, n);
  run ("int0x30", nop_int, n);
  if (sys_info () & 1)
    run ("sysenter", nop_fast, n);
  else
    printf ("sysenter  not supported by this CPU/emulator\n");
  return 0;
}
