#ifndef VM_SWAP_H
#define VM_SWAP_H

#include <stddef.h>

/** A slot holds one page.  SWAP_NONE means "no slot". */
#define SWAP_NONE ((size_t) -1)

void swap_init (void);

/** Writes the page at KPAGE to a free slot and returns it, or SWAP_NONE if
   swap is full or absent. */
size_t swap_out (const void *kpage);

/** Reads slot SLOT into KPAGE.  The slot stays allocated. */
void swap_in (size_t slot, void *kpage);

/** Releases SLOT. */
void swap_free (size_t slot);

#endif /* vm/swap.h */
