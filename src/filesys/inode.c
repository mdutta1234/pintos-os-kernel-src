#include "filesys/inode.h"
#include <list.h>
#include <debug.h>
#include <round.h>
#include <string.h>
#include "filesys/cache.h"
#include "filesys/filesys.h"
#include "filesys/free-map.h"
#include "filesys/inode-map.h"
#include "threads/malloc.h"

/** Identifies an inode. */
#define INODE_MAGIC 0x494e4f44

/** On-disk inode.  Files are indexed: INODE_DIRECT_CNT direct sectors,
   one indirect and one doubly indirect sector (see inode-map.h).  A zero
   sector number means "not allocated"; sectors 0 and 1 are reserved for
   the free map and root directory, so 0 is never a data sector.
   Must be exactly BLOCK_SECTOR_SIZE bytes long. */
struct inode_disk
  {
    block_sector_t direct[INODE_DIRECT_CNT];
    block_sector_t indirect;            /**< Table of data sectors. */
    block_sector_t double_indirect;     /**< Table of indirect tables. */
    off_t length;                       /**< File size in bytes. */
    unsigned magic;                     /**< Magic number. */
    uint32_t is_dir;                    /**< Reserved for directories. */
  };

/** Returns the number of sectors to allocate for an inode SIZE
   bytes long. */
static inline size_t
bytes_to_sectors (off_t size)
{
  return DIV_ROUND_UP (size, BLOCK_SECTOR_SIZE);
}

/** In-memory inode. */
struct inode 
  {
    struct list_elem elem;              /**< Element in inode list. */
    block_sector_t sector;              /**< Sector number of disk location. */
    int open_cnt;                       /**< Number of openers. */
    bool removed;                       /**< True if deleted, false otherwise. */
    int deny_write_cnt;                 /**< 0: writes ok, >0: deny writes. */
    struct inode_disk data;             /**< Inode content. */
  };

/** Allocates one sector and fills it with zeros.  Returns 0 if the disk
   is full. */
static block_sector_t
alloc_zeroed (void)
{
  static const uint8_t zeros[BLOCK_SECTOR_SIZE];
  block_sector_t sector;

  if (!free_map_allocate (1, &sector))
    return 0;
  cache_write (sector, zeros, 0, BLOCK_SECTOR_SIZE);
  return sector;
}

/** Returns the sector number stored in slot SLOT of index sector TABLE.
   If it is empty and CREATE, allocates a zeroed sector and records it.
   Returns 0 if empty (or allocation failed). */
static block_sector_t
table_slot (block_sector_t table, unsigned slot, bool create)
{
  block_sector_t sector;

  cache_read (table, &sector, slot * sizeof sector, sizeof sector);
  if (sector == 0 && create)
    {
      sector = alloc_zeroed ();
      if (sector != 0)
        cache_write (table, &sector, slot * sizeof sector, sizeof sector);
    }
  return sector;
}

/** Returns the disk sector holding sector number IDX of the file
   described by D, or 0 if there is none.  If CREATE, allocates any
   missing data and index sectors (zero filled) and updates D. */
static block_sector_t
disk_sector (struct inode_disk *d, size_t idx, bool create)
{
  struct inode_map_pos pos;
  block_sector_t sector;

  if (!inode_map_locate (idx, &pos))
    return 0;

  switch (pos.kind)
    {
    case INODE_MAP_DIRECT:
      if (d->direct[pos.a] == 0 && create)
        d->direct[pos.a] = alloc_zeroed ();
      return d->direct[pos.a];

    case INODE_MAP_INDIRECT:
      if (d->indirect == 0)
        {
          if (!create)
            return 0;
          d->indirect = alloc_zeroed ();
          if (d->indirect == 0)
            return 0;
        }
      return table_slot (d->indirect, pos.a, create);

    case INODE_MAP_DOUBLE:
      if (d->double_indirect == 0)
        {
          if (!create)
            return 0;
          d->double_indirect = alloc_zeroed ();
          if (d->double_indirect == 0)
            return 0;
        }
      sector = table_slot (d->double_indirect, pos.a, create);
      if (sector == 0)
        return 0;
      return table_slot (sector, pos.b, create);
    }
  return 0;
}

/** Makes sure every sector needed for NEW_LENGTH bytes is allocated in D.
   Does not change D->length.  Sectors allocated before a failure stay
   recorded in D, so they are reused by a later attempt and freed with the
   file.  Returns false if the file would be too large or the disk is full. */
static bool
grow_disk (struct inode_disk *d, off_t new_length)
{
  size_t i, first, last;

  if (new_length < 0 || (long long) new_length > INODE_MAX_BYTES)
    return false;
  first = bytes_to_sectors (d->length);
  last = bytes_to_sectors (new_length);
  for (i = first; i < last; i++)
    if (disk_sector (d, i, true) == 0)
      return false;
  return true;
}

/** Frees index sector TABLE and everything below it.  DEPTH 1: its slots
   are data sectors.  DEPTH 2: its slots are depth 1 tables. */
static void
release_table (block_sector_t table, int depth)
{
  unsigned i;

  for (i = 0; i < INODE_PTRS_PER_SECTOR; i++)
    {
      block_sector_t sector;
      cache_read (table, &sector, i * sizeof sector, sizeof sector);
      if (sector == 0)
        continue;
      if (depth == 2)
        release_table (sector, 1);
      else
        free_map_release (sector, 1);
    }
  free_map_release (table, 1);
}

/** Frees every data and index sector recorded in D (not the inode's own
   sector). */
static void
release_all (struct inode_disk *d)
{
  size_t i;

  for (i = 0; i < INODE_DIRECT_CNT; i++)
    if (d->direct[i] != 0)
      {
        free_map_release (d->direct[i], 1);
        d->direct[i] = 0;
      }
  if (d->indirect != 0)
    {
      release_table (d->indirect, 1);
      d->indirect = 0;
    }
  if (d->double_indirect != 0)
    {
      release_table (d->double_indirect, 2);
      d->double_indirect = 0;
    }
}

/** Returns the block device sector that contains byte offset POS
   within INODE.
   Returns -1 if INODE does not contain data for a byte at offset
   POS. */
static block_sector_t
byte_to_sector (const struct inode *inode, off_t pos) 
{
  block_sector_t sector;

  ASSERT (inode != NULL);
  if (pos < 0 || pos >= inode->data.length)
    return -1;
  /* Reading never allocates, so the const cast is safe. */
  sector = disk_sector ((struct inode_disk *) &inode->data,
                        pos / BLOCK_SECTOR_SIZE, false);
  return sector == 0 ? (block_sector_t) -1 : sector;
}

/** List of open inodes, so that opening a single inode twice
   returns the same `struct inode'. */
static struct list open_inodes;

/** Initializes the inode module. */
void
inode_init (void) 
{
  list_init (&open_inodes);
}

/** Initializes an inode with LENGTH bytes of zeroed data and
   writes the new inode to sector SECTOR on the file system
   device.
   Returns true if successful.
   Returns false if memory or disk allocation fails. */
static bool
create_common (block_sector_t sector, off_t length, bool is_dir)
{
  struct inode_disk *disk_inode = NULL;
  bool success = false;

  ASSERT (length >= 0);

  /* If this assertion fails, the inode structure is not exactly
     one sector in size, and you should fix that. */
  ASSERT (sizeof *disk_inode == BLOCK_SECTOR_SIZE);

  disk_inode = calloc (1, sizeof *disk_inode);
  if (disk_inode != NULL)
    {
      disk_inode->magic = INODE_MAGIC;
      disk_inode->is_dir = is_dir;
      if (grow_disk (disk_inode, length))
        {
          disk_inode->length = length;
          cache_write (sector, disk_inode, 0, BLOCK_SECTOR_SIZE);
          success = true;
        }
      else
        release_all (disk_inode);
      free (disk_inode);
    }
  return success;
}

bool
inode_create (block_sector_t sector, off_t length)
{
  return create_common (sector, length, false);
}

/** Like inode_create(), but the new inode is a directory. */
bool
inode_create_dir (block_sector_t sector, off_t length)
{
  return create_common (sector, length, true);
}

/** Returns true if INODE is a directory. */
bool
inode_is_dir (const struct inode *inode)
{
  return inode->data.is_dir != 0;
}

/** Returns true if INODE has been marked for deletion. */
bool
inode_is_removed (const struct inode *inode)
{
  return inode->removed;
}

/** Returns how many times INODE is currently open. */
int
inode_open_cnt (const struct inode *inode)
{
  return inode->open_cnt;
}

/** Reads an inode from SECTOR
   and returns a `struct inode' that contains it.
   Returns a null pointer if memory allocation fails. */
struct inode *
inode_open (block_sector_t sector)
{
  struct list_elem *e;
  struct inode *inode;

  /* Check whether this inode is already open. */
  for (e = list_begin (&open_inodes); e != list_end (&open_inodes);
       e = list_next (e)) 
    {
      inode = list_entry (e, struct inode, elem);
      if (inode->sector == sector) 
        {
          inode_reopen (inode);
          return inode; 
        }
    }

  /* Allocate memory. */
  inode = malloc (sizeof *inode);
  if (inode == NULL)
    return NULL;

  /* Initialize. */
  list_push_front (&open_inodes, &inode->elem);
  inode->sector = sector;
  inode->open_cnt = 1;
  inode->deny_write_cnt = 0;
  inode->removed = false;
  cache_read (inode->sector, &inode->data, 0, BLOCK_SECTOR_SIZE);
  return inode;
}

/** Reopens and returns INODE. */
struct inode *
inode_reopen (struct inode *inode)
{
  if (inode != NULL)
    inode->open_cnt++;
  return inode;
}

/** Returns INODE's inode number. */
block_sector_t
inode_get_inumber (const struct inode *inode)
{
  return inode->sector;
}

/** Closes INODE and writes it to disk.
   If this was the last reference to INODE, frees its memory.
   If INODE was also a removed inode, frees its blocks. */
void
inode_close (struct inode *inode) 
{
  /* Ignore null pointer. */
  if (inode == NULL)
    return;

  /* Release resources if this was the last opener. */
  if (--inode->open_cnt == 0)
    {
      /* Remove from inode list and release lock. */
      list_remove (&inode->elem);
 
      if (inode->removed) 
        {
          /* Deallocate every block, then the inode's own sector. */
          release_all (&inode->data);
          free_map_release (inode->sector, 1);
        }
      else
        cache_write (inode->sector, &inode->data, 0, BLOCK_SECTOR_SIZE);

      free (inode); 
    }
}

/** Marks INODE to be deleted when it is closed by the last caller who
   has it open. */
void
inode_remove (struct inode *inode) 
{
  ASSERT (inode != NULL);
  inode->removed = true;
}

/** Reads SIZE bytes from INODE into BUFFER, starting at position OFFSET.
   Returns the number of bytes actually read, which may be less
   than SIZE if an error occurs or end of file is reached. */
off_t
inode_read_at (struct inode *inode, void *buffer_, off_t size, off_t offset) 
{
  uint8_t *buffer = buffer_;
  off_t bytes_read = 0;

  while (size > 0) 
    {
      /* Disk sector to read, starting byte offset within sector. */
      block_sector_t sector_idx = byte_to_sector (inode, offset);
      int sector_ofs = offset % BLOCK_SECTOR_SIZE;

      /* Bytes left in inode, bytes left in sector, lesser of the two. */
      off_t inode_left = inode_length (inode) - offset;
      int sector_left = BLOCK_SECTOR_SIZE - sector_ofs;
      int min_left = inode_left < sector_left ? inode_left : sector_left;

      /* Number of bytes to actually copy out of this sector. */
      int chunk_size = size < min_left ? size : min_left;
      if (chunk_size <= 0 || sector_idx == (block_sector_t) -1)
        break;

      cache_read (sector_idx, buffer + bytes_read, sector_ofs, chunk_size);
      
      /* Advance. */
      size -= chunk_size;
      offset += chunk_size;
      bytes_read += chunk_size;
    }

  return bytes_read;
}

/** Writes SIZE bytes from BUFFER into INODE, starting at OFFSET.
   Returns the number of bytes actually written, which may be
   less than SIZE if the file reaches its maximum size or the disk
   is full.  A write past the end of file extends the file; any gap
   between the old end and OFFSET reads as zeros. */
off_t
inode_write_at (struct inode *inode, const void *buffer_, off_t size,
                off_t offset) 
{
  const uint8_t *buffer = buffer_;
  off_t bytes_written = 0;

  if (inode->deny_write_cnt || size <= 0 || offset < 0)
    return 0;

  /* A file cannot grow past its largest indexable size. */
  if ((long long) offset >= INODE_MAX_BYTES)
    return 0;
  if ((long long) offset + size > INODE_MAX_BYTES)
    size = (off_t) (INODE_MAX_BYTES - offset);

  if (offset + size > inode->data.length)
    {
      bool grown = grow_disk (&inode->data, offset + size);
      if (grown)
        inode->data.length = offset + size;
      /* Record the new length and any new index entries, even after a
         partial failure, so the sectors are not forgotten. */
      cache_write (inode->sector, &inode->data, 0, BLOCK_SECTOR_SIZE);
      if (!grown)
        return 0;
    }

  while (size > 0) 
    {
      /* Sector to write, starting byte offset within sector. */
      block_sector_t sector_idx = byte_to_sector (inode, offset);
      int sector_ofs = offset % BLOCK_SECTOR_SIZE;

      /* Bytes left in inode, bytes left in sector, lesser of the two. */
      off_t inode_left = inode_length (inode) - offset;
      int sector_left = BLOCK_SECTOR_SIZE - sector_ofs;
      int min_left = inode_left < sector_left ? inode_left : sector_left;

      /* Number of bytes to actually write into this sector. */
      int chunk_size = size < min_left ? size : min_left;
      if (chunk_size <= 0 || sector_idx == (block_sector_t) -1)
        break;

      cache_write (sector_idx, buffer + bytes_written, sector_ofs,
                   chunk_size);

      /* Advance. */
      size -= chunk_size;
      offset += chunk_size;
      bytes_written += chunk_size;
    }

  return bytes_written;
}

/** Disables writes to INODE.
   May be called at most once per inode opener. */
void
inode_deny_write (struct inode *inode) 
{
  inode->deny_write_cnt++;
  ASSERT (inode->deny_write_cnt <= inode->open_cnt);
}

/** Re-enables writes to INODE.
   Must be called once by each inode opener who has called
   inode_deny_write() on the inode, before closing the inode. */
void
inode_allow_write (struct inode *inode) 
{
  ASSERT (inode->deny_write_cnt > 0);
  ASSERT (inode->deny_write_cnt <= inode->open_cnt);
  inode->deny_write_cnt--;
}

/** Returns the length, in bytes, of INODE's data. */
off_t
inode_length (const struct inode *inode)
{
  return inode->data.length;
}
