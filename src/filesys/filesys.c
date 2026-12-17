#include "filesys/filesys.h"
#include <debug.h>
#include <stdio.h>
#include <string.h>
#include "devices/timer.h"
#include "filesys/cache.h"
#include "filesys/file.h"
#include "filesys/free-map.h"
#include "filesys/inode.h"
#include "filesys/directory.h"
#include "threads/thread.h"

/** Partition that contains the file system. */
struct block *fs_device;

static void do_format (void);
static void cache_flusher (void *aux);

/** Seconds between background write-backs of the buffer cache. */
#define FLUSH_INTERVAL_SECONDS 5

/** Background thread: periodically writes dirty cache entries to disk so
   that a crash loses at most a few seconds of data. */
static void
cache_flusher (void *aux UNUSED)
{
  for (;;)
    {
      timer_sleep (FLUSH_INTERVAL_SECONDS * TIMER_FREQ);
      cache_flush ();
    }
}

/** Initializes the file system module.
   If FORMAT is true, reformats the file system. */
void
filesys_init (bool format) 
{
  fs_device = block_get_role (BLOCK_FILESYS);
  if (fs_device == NULL)
    PANIC ("No file system device found, can't initialize file system.");

  cache_init ();
  inode_init ();
  free_map_init ();

  if (format) 
    do_format ();

  free_map_open ();
  thread_create ("cache-flush", PRI_DEFAULT, cache_flusher, NULL);
}

/** Shuts down the file system module, writing any unwritten data
   to disk. */
void
filesys_done (void) 
{
  free_map_close ();
  cache_flush ();
}

/** Extracts the next path component from *SRCP into PART (at most
   NAME_MAX characters).  Returns 1 if one was found, 0 at the end of the
   path, -1 if the component is too long. */
static int
next_part (const char **srcp, char part[NAME_MAX + 1])
{
  const char *src = *srcp;
  size_t n = 0;

  while (*src == '/')
    src++;
  if (*src == '\0')
    {
      *srcp = src;
      return 0;
    }
  while (*src != '/' && *src != '\0')
    {
      if (n >= NAME_MAX)
        return -1;
      part[n++] = *src++;
    }
  part[n] = '\0';
  *srcp = src;
  return 1;
}

/** Resolves PATH (absolute, or relative to the working directory) up to
   but not including its last component.  On success opens that directory
   into *DIRP (the caller closes it), puts the last component in NAME and
   returns true.  A path made only of slashes names the root, reported as
   the component ".".  Fails if PATH is empty, a component is too long, or
   an intermediate component is missing or not a directory. */
static bool
resolve (const char *path, struct dir **dirp, char name[NAME_MAX + 1])
{
  struct dir *cwd = thread_current ()->cwd;
  struct dir *dir;
  char next[NAME_MAX + 1];
  const char *src = path;
  int r;

  if (*path == '\0')
    return false;
  if (*path == '/' || cwd == NULL)
    dir = dir_open_root ();
  else if (inode_is_removed (dir_get_inode (cwd)))
    return false;               /* working directory was deleted */
  else
    dir = dir_reopen (cwd);
  if (dir == NULL)
    return false;

  r = next_part (&src, name);
  if (r < 0)
    goto fail;
  if (r == 0)
    {
      strlcpy (name, ".", NAME_MAX + 1);
      *dirp = dir;
      return true;
    }
  for (;;)
    {
      struct inode *inode;

      r = next_part (&src, next);
      if (r < 0)
        goto fail;
      if (r == 0)
        break;
      /* NAME is an intermediate component: descend into it. */
      if (!dir_lookup (dir, name, &inode))
        goto fail;
      if (!inode_is_dir (inode))
        {
          inode_close (inode);
          goto fail;
        }
      dir_close (dir);
      dir = dir_open (inode);
      if (dir == NULL)
        return false;
      strlcpy (name, next, NAME_MAX + 1);
    }
  *dirp = dir;
  return true;

 fail:
  dir_close (dir);
  return false;
}

/** Creates a file at PATH with the given INITIAL_SIZE.
   Returns true if successful, false otherwise.
   Fails if PATH already exists, or if internal memory allocation fails. */
bool
filesys_create (const char *path, off_t initial_size) 
{
  block_sector_t inode_sector = 0;
  struct dir *dir = NULL;
  char name[NAME_MAX + 1];
  bool success = (resolve (path, &dir, name)
                  && free_map_allocate (1, &inode_sector)
                  && inode_create (inode_sector, initial_size)
                  && dir_add (dir, name, inode_sector));
  if (!success && inode_sector != 0) 
    free_map_release (inode_sector, 1);
  dir_close (dir);
  return success;
}

/** Creates a directory at PATH.  Returns true if successful. */
bool
filesys_mkdir (const char *path)
{
  block_sector_t sector = 0;
  struct dir *dir = NULL;
  char name[NAME_MAX + 1];
  bool success = false;

  if (resolve (path, &dir, name) && free_map_allocate (1, &sector))
    {
      success = dir_create (sector, 16,
                            inode_get_inumber (dir_get_inode (dir)));
      if (success && !dir_add (dir, name, sector))
        {
          /* Undo: the new directory exists on disk but is unreachable. */
          struct inode *inode = inode_open (sector);
          if (inode != NULL)
            {
              inode_remove (inode);
              inode_close (inode);
            }
          success = false;
        }
      else if (!success)
        free_map_release (sector, 1);
    }
  dir_close (dir);
  return success;
}

/** Opens the file or directory at PATH.
   Returns the new file if successful or a null pointer otherwise. */
struct file *
filesys_open (const char *path)
{
  struct dir *dir = NULL;
  struct inode *inode = NULL;
  char name[NAME_MAX + 1];

  if (resolve (path, &dir, name))
    dir_lookup (dir, name, &inode);
  dir_close (dir);
  return file_open (inode);
}

/** Deletes the file or empty directory at PATH.
   Returns true if successful, false on failure. */
bool
filesys_remove (const char *path) 
{
  struct dir *dir = NULL;
  char name[NAME_MAX + 1];
  bool success = resolve (path, &dir, name) && dir_remove (dir, name);
  dir_close (dir); 
  return success;
}

/** Makes PATH the calling process's working directory. */
bool
filesys_chdir (const char *path)
{
  struct dir *dir = NULL;
  struct inode *inode = NULL;
  struct thread *cur = thread_current ();
  char name[NAME_MAX + 1];

  if (resolve (path, &dir, name))
    dir_lookup (dir, name, &inode);
  dir_close (dir);
  if (inode == NULL)
    return false;
  if (!inode_is_dir (inode))
    {
      inode_close (inode);
      return false;
    }
  dir = dir_open (inode);
  if (dir == NULL)
    return false;
  dir_close (cur->cwd);
  cur->cwd = dir;
  return true;
}

/** Formats the file system. */
static void
do_format (void)
{
  printf ("Formatting file system...");
  free_map_create ();
  if (!dir_create (ROOT_DIR_SECTOR, 16, ROOT_DIR_SECTOR))
    PANIC ("root directory creation failed");
  free_map_close ();
  printf ("done.\n");
}
