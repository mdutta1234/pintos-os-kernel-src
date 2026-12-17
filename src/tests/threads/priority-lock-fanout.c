/** Stress test S2 (skewed load): one lock with many waiters of very
   different priorities.  When the holder releases it, the lock must
   be handed to the waiters in priority order, highest first. */

#include <stdio.h>
#include "tests/threads/tests.h"
#include "threads/init.h"
#include "threads/synch.h"
#include "threads/thread.h"
#include "devices/timer.h"

#define LOW_WAITERS 30
#define HIGH_PRIORITY (PRI_DEFAULT + 20)

static struct lock lock;
static struct semaphore done;
static int order[LOW_WAITERS + 1];      /**< Priorities, in acquisition order. */
static int next_pos;

static void waiter (void *);

void
test_priority_lock_fanout (void)
{
  int i, sorted = 1;

  /* This test assumes priority scheduling, not the MLFQS. */
  ASSERT (!thread_mlfqs);

  /* Make sure our priority is the default. */
  ASSERT (thread_get_priority () == PRI_DEFAULT);

  lock_init (&lock);
  sema_init (&done, 0);
  lock_acquire (&lock);

  for (i = 0; i < LOW_WAITERS; i++)
    {
      char name[16];
      snprintf (name, sizeof name, "low %d", i);
      thread_create (name, 1 + (i * 7) % 20, waiter, NULL);
    }
  /* Holding the lock, let every low-priority thread run and block on it. */
  timer_sleep (10);
  msg ("%d threads queued on one lock.", LOW_WAITERS);

  thread_create ("high", HIGH_PRIORITY, waiter, NULL);
  msg ("Holder priority is now %d (donated by the highest waiter).",
       thread_get_priority ());
  lock_release (&lock);

  for (i = 0; i < LOW_WAITERS + 1; i++)
    sema_down (&done);

  for (i = 1; i < LOW_WAITERS + 1; i++)
    if (order[i - 1] < order[i])
      sorted = 0;
  msg ("Highest priority thread acquired first: %s.",
       order[0] == HIGH_PRIORITY ? "yes" : "no");
  msg ("Acquisition order follows priority: %s.", sorted ? "yes" : "no");
  msg ("Holder priority restored to %d.", thread_get_priority ());
}

static void
waiter (void *aux UNUSED)
{
  lock_acquire (&lock);
  order[next_pos++] = thread_get_priority ();
  lock_release (&lock);
  sema_up (&done);
}
