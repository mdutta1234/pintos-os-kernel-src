#include "vm/swap.h"
#include <bitmap.h>
#include <debug.h>
#include <stdio.h>
#include "devices/block.h"
#include "threads/vaddr.h"

/* Callers hold vm_lock, so the bitmap needs no lock of its own. */

#define SECTORS_PER_PAGE (PGSIZE / BLOCK_SECTOR_SIZE)

static struct block *swap_dev;
static struct bitmap *used;             /**< One bit per slot. */

void
swap_init (void)
{
  swap_dev = block_get_role (BLOCK_SWAP);
  if (swap_dev == NULL)
    return;
  used = bitmap_create (block_size (swap_dev) / SECTORS_PER_PAGE);
  if (used == NULL)
    PANIC ("swap bitmap allocation failed");
}

size_t
swap_out (const void *kpage)
{
  size_t slot, i;

  if (used == NULL)
    return SWAP_NONE;
  slot = bitmap_scan_and_flip (used, 0, 1, false);
  if (slot == BITMAP_ERROR)
    return SWAP_NONE;
  for (i = 0; i < SECTORS_PER_PAGE; i++)
    block_write (swap_dev, slot * SECTORS_PER_PAGE + i,
                 (const uint8_t *) kpage + i * BLOCK_SECTOR_SIZE);
  return slot;
}

void
swap_in (size_t slot, void *kpage)
{
  size_t i;

  ASSERT (used != NULL && bitmap_test (used, slot));
  for (i = 0; i < SECTORS_PER_PAGE; i++)
    block_read (swap_dev, slot * SECTORS_PER_PAGE + i,
                (uint8_t *) kpage + i * BLOCK_SECTOR_SIZE);
}

void
swap_free (size_t slot)
{
  ASSERT (used != NULL && bitmap_test (used, slot));
  bitmap_reset (used, slot);
}
