#ifndef THREADS_KGLUE_H
#define THREADS_KGLUE_H

/* Kernel glue for the C++ Turbo components (src/turbo/):
     - fixed-size object pools (turbo::SlabPool) with a malloc fallback,
     - an event ring (turbo::SpscRing) with counters, for telemetry. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- object pools ---- */

enum kpool_id
  {
    KPOOL_FD,                   /**< struct fd_entry (open files). */
    KPOOL_PAGE,                 /**< struct page (virtual memory). */
    KPOOL_BENCH,                /**< Used only by the -kbench self-benchmark. */
    KPOOL_CNT
  };

/* Carves PAGES pages out of the kernel pool for objects of OBJ_SIZE bytes.
   If that fails the pool stays empty and every request falls back to
   malloc. */
void kpool_init (enum kpool_id, size_t obj_size, size_t pages);

/* Allocates an object: from the pool if it has room, else from malloc.
   Returns NULL only if both are exhausted. */
void *kpool_alloc (enum kpool_id);

/* Frees an object obtained from kpool_alloc. */
void kpool_free (enum kpool_id, void *);

/* ---- telemetry ---- */

enum tele_kind
  {
    EV_SYSCALL,                 /**< arg: system call number. */
    EV_PAGE_FAULT,              /**< arg: 1 if raised in user mode. */
    EV_EVICT,                   /**< arg: 1 if the page was dirty. */
    EV_EXEC,
    EV_EXIT,
    EV_KIND_CNT
  };

/* 0 = off, 1 = human-readable summary at shutdown, 2 = one JSON line. */
extern int tele_enabled;

void tele_push (enum tele_kind, unsigned arg);
void tele_drain (void);
void tele_report (void);

/* ---- in-kernel micro-benchmark (-kbench): slab pool vs malloc ---- */

extern int kbench_enabled;
void kbench_run (void);

/* Cheap enough to leave in hot paths: one load and one branch when off. */
static inline void
tele_event (enum tele_kind kind, unsigned arg)
{
  if (tele_enabled)
    tele_push (kind, arg);
}

#ifdef __cplusplus
}
#endif

#endif /* threads/kglue.h */
