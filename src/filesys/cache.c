#include "filesys/cache.h"
#include <debug.h>
#include <string.h>
#include "filesys/filesys.h"
#include "threads/synch.h"

/** Number of sectors held in memory. */
#define CACHE_SIZE 64

struct cache_entry
  {
    block_sector_t sector;
    bool valid;
    bool dirty;
    bool accessed;                      /**< Second-chance bit for the clock. */
    uint8_t data[BLOCK_SECTOR_SIZE];
  };

static struct cache_entry cache[CACHE_SIZE];
static struct lock cache_lock;
static size_t clock_hand;
static unsigned long hits, misses;

void
cache_init (void)
{
  lock_init (&cache_lock);
  memset (cache, 0, sizeof cache);
  clock_hand = 0;
  hits = misses = 0;
}

static struct cache_entry *
lookup (block_sector_t sector)
{
  size_t i;
  for (i = 0; i < CACHE_SIZE; i++)
    if (cache[i].valid && cache[i].sector == sector)
      return &cache[i];
  return NULL;
}

/** Picks an entry to reuse: an empty one if any, else the first entry the
   clock hand finds without its accessed bit. */
static struct cache_entry *
pick_victim (void)
{
  size_t i;

  for (i = 0; i < CACHE_SIZE; i++)
    if (!cache[i].valid)
      return &cache[i];
  for (;;)
    {
      struct cache_entry *e = &cache[clock_hand];
      clock_hand = (clock_hand + 1) % CACHE_SIZE;
      if (!e->accessed)
        return e;
      e->accessed = false;
    }
}

/** Returns the entry for SECTOR, loading it if needed.  If
   WILL_OVERWRITE_ALL, a missing sector is not read from disk.  Caller
   holds cache_lock. */
static struct cache_entry *
get_entry (block_sector_t sector, bool will_overwrite_all)
{
  struct cache_entry *e = lookup (sector);

  if (e != NULL)
    {
      hits++;
      e->accessed = true;
      return e;
    }

  misses++;
  e = pick_victim ();
  if (e->valid && e->dirty)
    block_write (fs_device, e->sector, e->data);
  e->valid = true;
  e->dirty = false;
  e->accessed = true;
  e->sector = sector;
  if (will_overwrite_all)
    memset (e->data, 0, BLOCK_SECTOR_SIZE);
  else
    block_read (fs_device, sector, e->data);
  return e;
}

void
cache_read (block_sector_t sector, void *buf, int ofs, int size)
{
  struct cache_entry *e;

  ASSERT (ofs >= 0 && size >= 0 && ofs + size <= BLOCK_SECTOR_SIZE);
  lock_acquire (&cache_lock);
  e = get_entry (sector, false);
  memcpy (buf, e->data + ofs, size);
  lock_release (&cache_lock);
}

void
cache_write (block_sector_t sector, const void *buf, int ofs, int size)
{
  struct cache_entry *e;

  ASSERT (ofs >= 0 && size >= 0 && ofs + size <= BLOCK_SECTOR_SIZE);
  lock_acquire (&cache_lock);
  e = get_entry (sector, ofs == 0 && size == BLOCK_SECTOR_SIZE);
  memcpy (e->data + ofs, buf, size);
  e->dirty = true;
  lock_release (&cache_lock);
}

void
cache_flush (void)
{
  size_t i;

  lock_acquire (&cache_lock);
  for (i = 0; i < CACHE_SIZE; i++)
    if (cache[i].valid && cache[i].dirty)
      {
        block_write (fs_device, cache[i].sector, cache[i].data);
        cache[i].dirty = false;
      }
  lock_release (&cache_lock);
}

void
cache_invalidate (void)
{
  size_t i;

  cache_flush ();
  lock_acquire (&cache_lock);
  for (i = 0; i < CACHE_SIZE; i++)
    cache[i].valid = false;
  lock_release (&cache_lock);
}

void
cache_stats (unsigned long *h, unsigned long *m)
{
  lock_acquire (&cache_lock);
  *h = hits;
  *m = misses;
  lock_release (&cache_lock);
}

void
cache_reset_stats (void)
{
  lock_acquire (&cache_lock);
  hits = misses = 0;
  lock_release (&cache_lock);
}
