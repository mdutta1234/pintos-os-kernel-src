/* In-memory block device, free map, lock and panic for host tests of the
   real src/filesys/inode.c and cache.c. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fsshim.h"
#include "devices/block.h"
#include "threads/synch.h"
#include "threads/malloc.h"
#include "filesys/free-map.h"
#include "filesys/filesys.h"

static unsigned char *disk;
static unsigned char *used;
static unsigned nsectors, nfree;
static unsigned long reads, writes;
static struct block *dummy = (struct block *) 1;
struct block *fs_device;

void
debug_panic (const char *file, int line, const char *fn, const char *fmt, ...)
{
  va_list ap;
  fprintf (stderr, "PANIC %s:%d %s: ", file, line, fn);
  va_start (ap, fmt);
  vfprintf (stderr, fmt, ap);
  va_end (ap);
  fputc ('\n', stderr);
  abort ();
}

void
shim_disk_reset (unsigned sectors)
{
  free (disk); free (used);
  disk = calloc (sectors, BLOCK_SECTOR_SIZE);
  used = calloc (sectors, 1);
  nsectors = sectors;
  used[0] = used[1] = 1;               /* free map + root dir, as in Pintos */
  nfree = sectors - 2;
  reads = writes = 0;
  fs_device = dummy;
}

unsigned shim_free_sectors (void) { return nfree; }
unsigned long shim_dev_reads (void) { return reads; }
unsigned long shim_dev_writes (void) { return writes; }
void shim_clear_counters (void) { reads = writes = 0; }
void shim_disk_read_raw (unsigned s, void *b)
{ memcpy (b, disk + (size_t) s * BLOCK_SECTOR_SIZE, BLOCK_SECTOR_SIZE); }

block_sector_t block_size (struct block *b) { (void) b; return nsectors; }

void
block_read (struct block *b, block_sector_t s, void *buf)
{
  (void) b;
  if (s >= nsectors) debug_panic (__FILE__, __LINE__, __func__, "sector %u out of range", s);
  reads++;
  memcpy (buf, disk + (size_t) s * BLOCK_SECTOR_SIZE, BLOCK_SECTOR_SIZE);
}

void
block_write (struct block *b, block_sector_t s, const void *buf)
{
  (void) b;
  if (s >= nsectors) debug_panic (__FILE__, __LINE__, __func__, "sector %u out of range", s);
  writes++;
  memcpy (disk + (size_t) s * BLOCK_SECTOR_SIZE, buf, BLOCK_SECTOR_SIZE);
}

bool
free_map_allocate (size_t cnt, block_sector_t *out)
{
  if (cnt != 1) debug_panic (__FILE__, __LINE__, __func__, "cnt != 1");
  for (unsigned i = 2; i < nsectors; i++)
    if (!used[i]) { used[i] = 1; nfree--; *out = i; return true; }
  return false;
}

void
free_map_release (block_sector_t s, size_t cnt)
{
  if (cnt != 1) debug_panic (__FILE__, __LINE__, __func__, "cnt != 1");
  if (s < 2 || s >= nsectors || !used[s])
    debug_panic (__FILE__, __LINE__, __func__, "bad release of %u", s);
  used[s] = 0; nfree++;
}

void lock_init (struct lock *l) { l->held = 0; }
void lock_acquire (struct lock *l)
{ if (l->held) debug_panic (__FILE__, __LINE__, __func__, "lock re-entered"); l->held = 1; }
void lock_release (struct lock *l)
{ if (!l->held) debug_panic (__FILE__, __LINE__, __func__, "release of unheld lock"); l->held = 0; }
