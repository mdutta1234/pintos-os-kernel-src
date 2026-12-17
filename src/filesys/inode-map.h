#ifndef FILESYS_INODE_MAP_H
#define FILESYS_INODE_MAP_H

/* Where a file's Nth sector is recorded in its inode.

   Pure arithmetic with no kernel dependencies, so it is unit-tested on
   the host.  An inode holds INODE_DIRECT_CNT direct sector numbers, one
   indirect sector (a table of 128 sector numbers) and one doubly
   indirect sector (a table of 128 indirect tables). */

#include <stdbool.h>
#include <stddef.h>

#define INODE_DIRECT_CNT 123
#define INODE_PTRS_PER_SECTOR 128
#define INODE_MAX_SECTORS \
  (INODE_DIRECT_CNT + INODE_PTRS_PER_SECTOR \
   + INODE_PTRS_PER_SECTOR * INODE_PTRS_PER_SECTOR)
#define INODE_MAX_BYTES ((long long) INODE_MAX_SECTORS * 512)

enum inode_map_kind
  {
    INODE_MAP_DIRECT,           /**< direct[a] */
    INODE_MAP_INDIRECT,         /**< indirect table, slot a */
    INODE_MAP_DOUBLE            /**< double_indirect table slot a, then slot b */
  };

struct inode_map_pos
  {
    enum inode_map_kind kind;
    unsigned a;
    unsigned b;
  };

/** Finds where sector number IDX (0 = the file's first sector) is
   recorded.  Returns false if IDX is beyond the largest possible file. */
static inline bool
inode_map_locate (size_t idx, struct inode_map_pos *pos)
{
  if (idx < INODE_DIRECT_CNT)
    {
      pos->kind = INODE_MAP_DIRECT;
      pos->a = (unsigned) idx;
      pos->b = 0;
      return true;
    }
  idx -= INODE_DIRECT_CNT;
  if (idx < INODE_PTRS_PER_SECTOR)
    {
      pos->kind = INODE_MAP_INDIRECT;
      pos->a = (unsigned) idx;
      pos->b = 0;
      return true;
    }
  idx -= INODE_PTRS_PER_SECTOR;
  if (idx < (size_t) INODE_PTRS_PER_SECTOR * INODE_PTRS_PER_SECTOR)
    {
      pos->kind = INODE_MAP_DOUBLE;
      pos->a = (unsigned) (idx / INODE_PTRS_PER_SECTOR);
      pos->b = (unsigned) (idx % INODE_PTRS_PER_SECTOR);
      return true;
    }
  return false;
}

#endif /* filesys/inode-map.h */
