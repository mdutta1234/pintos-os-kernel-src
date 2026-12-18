#ifndef VM_CLOCK_H
#define VM_CLOCK_H

/* Second-chance ("clock") victim selection, with no kernel dependencies so
   that it can be unit-tested on the host.

   N slots are arranged in a circle.  *HAND is where the sweep resumes.
   CANDIDATE(i) says whether slot i may be evicted at all (in use and not
   pinned).  ACCESSED(i) returns slot i's accessed bit and clears it.

   Returns the chosen slot and leaves *HAND just after it, or -1 if no
   slot can be evicted.  Two full sweeps are enough: the first clears every
   accessed bit it meets, so the second must find any candidate. */

#include <stdbool.h>
#include <stddef.h>

typedef bool clock_candidate_fn (size_t slot, void *aux);
typedef bool clock_accessed_fn (size_t slot, void *aux);

static inline long
clock_pick (size_t n, size_t *hand, clock_candidate_fn *candidate,
            clock_accessed_fn *accessed, void *aux)
{
  size_t step;

  if (n == 0)
    return -1;
  for (step = 0; step < 2 * n; step++)
    {
      size_t slot = *hand % n;
      *hand = (slot + 1) % n;
      if (!candidate (slot, aux))
        continue;
      if (accessed (slot, aux))
        continue;
      return (long) slot;
    }
  return -1;
}

#endif /* vm/clock.h */
