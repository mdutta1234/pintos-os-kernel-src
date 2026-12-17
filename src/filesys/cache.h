#ifndef FILESYS_CACHE_H
#define FILESYS_CACHE_H

#include <stddef.h>
#include "devices/block.h"

/** Write-back buffer cache for the file system device.  All file system
   code reads and writes sectors through it. */

void cache_init (void);

/** Copies SIZE bytes at offset OFS of SECTOR into BUF. */
void cache_read (block_sector_t sector, void *buf, int ofs, int size);

/** Copies SIZE bytes from BUF to offset OFS of SECTOR.  A write of a
   whole sector does not read the old contents from disk. */
void cache_write (block_sector_t sector, const void *buf, int ofs, int size);

/** Writes every dirty entry back to the device. */
void cache_flush (void);

/** Flushes, then forgets everything cached (a cold cache). */
void cache_invalidate (void);

/** Number of cache hits and misses since boot or the last reset. */
void cache_stats (unsigned long *hits, unsigned long *misses);
void cache_reset_stats (void);

#endif /* filesys/cache.h */
