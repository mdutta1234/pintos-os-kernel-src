#ifndef VM_FRAME_H
#define VM_FRAME_H

#include <stdbool.h>
#include <stddef.h>

struct page;

/** One physical page of the user pool. */
struct frame
  {
    void *kpage;                /**< Kernel address, NULL while free. */
    struct page *page;          /**< Page held here, NULL while free. */
    int pin_cnt;                /**< Not evictable while > 0. */
  };

void frame_init (void);

/** Gets a frame for PAGE, evicting another page if memory is full.  The
   frame comes back pinned once.  Returns NULL if nothing can be evicted.
   Caller holds vm_lock. */
struct frame *frame_alloc (struct page *page);

/** Frees F's physical page.  Caller holds vm_lock. */
void frame_release (struct frame *f);

#endif /* vm/frame.h */
