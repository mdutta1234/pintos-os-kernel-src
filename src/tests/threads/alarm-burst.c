/** Stress test S4 (bursty load): creates many threads that are all
   due to wake up on the same tick, and checks that they all wake
   within a bounded window of each other and none wakes early. */

#include <stdio.h>
#include "tests/threads/tests.h"
#include "threads/init.h"
#include "threads/interrupt.h"
#include "threads/malloc.h"
#include "threads/synch.h"
#include "threads/thread.h"
#include "devices/timer.h"

#define BURST_THREADS 100

struct burst
  {
    int64_t wake_at;                    /**< Tick every thread sleeps until. */
    struct semaphore start;             /**< Released once all threads exist. */
  struct semaphore done;              /**< Upped once per finished thread. */
    int64_t woke[BURST_THREADS];        /**< Tick each thread actually woke. */
  };

static void burst_sleeper (void *);

void
test_alarm_burst (void)
{
  struct burst *b;
  int64_t first, last;
  int i;

  /* The MLFQS changes priorities while threads run. */
  ASSERT (!thread_mlfqs);

  b = malloc (sizeof *b);
  if (b == NULL)
    PANIC ("couldn't allocate memory for test");
  sema_init (&b->start, 0);
  sema_init (&b->done, 0);

  msg ("Creating %d threads that all sleep until the same tick.",
       BURST_THREADS);
  for (i = 0; i < BURST_THREADS; i++)
    {
      char name[16];
      snprintf (name, sizeof name, "burst %d", i);
      thread_create (name, PRI_DEFAULT + 1, burst_sleeper, b);
    }

  /* Creating 100 threads can take hundreds of ticks on a slow emulator, so
     choose the wake-up tick only after they all exist, then release them. */
  b->wake_at = timer_ticks () + 200;
  for (i = 0; i < BURST_THREADS; i++)
    sema_up (&b->start);

  for (i = 0; i < BURST_THREADS; i++)
    sema_down (&b->done);

  first = last = b->woke[0];
  for (i = 0; i < BURST_THREADS; i++)
    {
      if (b->woke[i] < first)
        first = b->woke[i];
      if (b->woke[i] > last)
        last = b->woke[i];
    }

  if (first < b->wake_at)
    fail ("a thread woke %d ticks early", (int) (b->wake_at - first));
  msg ("No thread woke early.");
  /* All threads become ready in the same timer interrupt, but each then
     needs the CPU to record its wake time, so the recorded times spread
     out by however long the machine takes to run them one after another.
     On a slow emulator that is tens of ticks; allow one tick per thread. */
  if (last - first > BURST_THREADS)
    fail ("wake-up times span %d ticks", (int) (last - first));
  msg ("All %d threads woke within %d ticks of each other.",
       BURST_THREADS, BURST_THREADS);
  free (b);
}

static void
burst_sleeper (void *b_)
{
  struct burst *b = b_;
  static int next_slot;
  int slot;
  enum intr_level old_level = intr_disable ();

  slot = next_slot++;
  intr_set_level (old_level);

  sema_down (&b->start);
  timer_sleep (b->wake_at - timer_ticks ());
  b->woke[slot] = timer_ticks ();
  sema_up (&b->done);
}
