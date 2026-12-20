#include "userprog/syscall.h"
#include <stdio.h>
#include <string.h>
#include <syscall-nr.h>
#include "devices/input.h"
#include "devices/shutdown.h"
#include "filesys/directory.h"
#include "filesys/file.h"
#include "filesys/inode.h"
#include "filesys/filesys.h"
#include "threads/interrupt.h"
#include "threads/malloc.h"
#include "threads/kglue.h"
#include "threads/thread.h"
#include "threads/vaddr.h"
#include "userprog/pagedir.h"
#include "userprog/process.h"
#include "userprog/sysenter.h"
#include "threads/palloc.h"
#ifdef VM
#include "vm/page.h"
#endif

/** Serializes all file system access. */
struct lock filesys_lock;

static void syscall_handler (struct intr_frame *);

void
syscall_init (void) 
{
  lock_init (&filesys_lock);
  sysenter_init ();
  intr_register_int (0x30, 3, INTR_ON, syscall_handler, "syscall");
}

/** Terminates the current process with STATUS. */
static void
sys_exit (int status)
{
  thread_current ()->exit_code = status;
  thread_exit ();
}

/** Returns true if the single user byte at P is mapped (and
   writable, if WRITE). */
static bool
byte_ok (const void *p, bool write)
{
  uint32_t *pd = thread_current ()->pagedir;

  if (p == NULL || !is_user_vaddr (p))
    return false;
#ifdef VM
  /* The page may simply not be loaded yet: ask the VM system whether the
     access is legal.  The actual access then page-faults it in. */
  (void) pd;
  return vm_valid_access (p, write, thread_current ()->user_esp);
#else
  if (pagedir_get_page (pd, p) == NULL)
    return false;
  return !write || pagedir_is_writable (pd, p);
#endif
}

/** Checks that all N bytes starting at P are valid user memory;
   kills the process if not. */
static void
check_buffer (const void *p, size_t n, bool write)
{
  const uint8_t *start = p;
  const uint8_t *page;

  if (n == 0)
    return;
  if (!byte_ok (start, write) || (uintptr_t) start + n < (uintptr_t) start
      || !is_user_vaddr (start + n - 1))
    sys_exit (-1);
  for (page = pg_round_up (start); page < start + n; page += PGSIZE)
    if (!byte_ok (page, write))
      sys_exit (-1);
}

/** Copies the NUL-terminated user string S into a fresh kernel page and
   returns it (the caller frees it with palloc_free_page).  Kills the
   process if the string is not valid user memory or is a page long.
   Using a kernel copy means no user memory is touched while the file
   system lock is held. */
static char *
copy_string (const char *s)
{
  char *buf = palloc_get_page (0);
  size_t i;

  if (buf == NULL)
    sys_exit (-1);
  for (i = 0; i < PGSIZE; i++)
    {
      if ((i == 0 || pg_ofs (s + i) == 0) && !byte_ok (s + i, false))
        break;
      buf[i] = s[i];
      if (buf[i] == '\0')
        return buf;
    }
  palloc_free_page (buf);
  sys_exit (-1);
  return NULL;
}

/** Pinning of user pages around file system calls (see sys_read). */
#ifdef VM
#define PIN(a, w) vm_pin ((a), (w))
#define UNPIN(a) vm_unpin ((a))
#else
#define PIN(a, w) true
#define UNPIN(a) ((void) 0)
#endif

/** Returns the Nth 32-bit argument of the system call. */
static uint32_t
arg (const struct intr_frame *f, int n)
{
  const uint32_t *p = (const uint32_t *) f->esp + n + 1;
  check_buffer (p, sizeof *p, false);
  return *p;
}

static struct fd_entry *
find_fd (int fd)
{
  struct thread *cur = thread_current ();
  struct list_elem *e;

  for (e = list_begin (&cur->fds); e != list_end (&cur->fds);
       e = list_next (e))
    {
      struct fd_entry *fe = list_entry (e, struct fd_entry, elem);
      if (fe->fd == fd)
        return fe;
    }
  return NULL;
}

static int
sys_open (const char *user_name)
{
  struct file *file;
  struct fd_entry *fe;
  char *name = copy_string (user_name);

  lock_acquire (&filesys_lock);
  file = filesys_open (name);
  palloc_free_page (name);
  if (file == NULL)
    {
      lock_release (&filesys_lock);
      return -1;
    }
  fe = kpool_alloc (KPOOL_FD);
  if (fe == NULL)
    {
      file_close (file);
      lock_release (&filesys_lock);
      return -1;
    }
  fe->file = file;
  fe->dir = NULL;
  if (inode_is_dir (file_get_inode (file)))
    {
      fe->dir = dir_open (inode_reopen (file_get_inode (file)));
      if (fe->dir == NULL)
        {
          kpool_free (KPOOL_FD, fe);
          file_close (file);
          lock_release (&filesys_lock);
          return -1;
        }
    }
  fe->fd = thread_current ()->next_fd++;
  list_push_back (&thread_current ()->fds, &fe->elem);
  lock_release (&filesys_lock);
  return fe->fd;
}

static int
sys_read (int fd, void *buf, unsigned size)
{
  struct fd_entry *fe;
  uint8_t *p = buf;
  unsigned done = 0;

  check_buffer (buf, size, true);
  if (fd == 0)
    {
      unsigned i;
      for (i = 0; i < size; i++)
        p[i] = input_getc ();
      return size;
    }
  fe = find_fd (fd);
  if (fe == NULL || fe->dir != NULL)
    return -1;
  /* One page at a time: the page is pinned in memory while the file
     system copies into it, so no page fault can happen (and need the
     file system lock again) in the middle. */
  while (done < size)
    {
      unsigned chunk = PGSIZE - pg_ofs (p + done);
      int n;

      if (chunk > size - done)
        chunk = size - done;
      if (!PIN (p + done, true))
        sys_exit (-1);
      lock_acquire (&filesys_lock);
      n = file_read (fe->file, p + done, chunk);
      lock_release (&filesys_lock);
      UNPIN (p + done);
      if (n < 0)
        return done > 0 ? (int) done : -1;
      done += n;
      if ((unsigned) n < chunk)
        break;
    }
  return done;
}

static int
sys_write (int fd, const void *buf, unsigned size)
{
  struct fd_entry *fe;
  const uint8_t *p = buf;
  unsigned done = 0;

  check_buffer (buf, size, false);
  if (fd == 1)
    {
      putbuf (buf, size);
      return size;
    }
  fe = find_fd (fd);
  if (fe == NULL || fe->dir != NULL)
    return -1;
  while (done < size)
    {
      unsigned chunk = PGSIZE - pg_ofs (p + done);
      int n;

      if (chunk > size - done)
        chunk = size - done;
      if (!PIN (p + done, false))
        sys_exit (-1);
      lock_acquire (&filesys_lock);
      n = file_write (fe->file, p + done, chunk);
      lock_release (&filesys_lock);
      UNPIN (p + done);
      if (n < 0)
        return done > 0 ? (int) done : -1;
      done += n;
      if ((unsigned) n < chunk)
        break;
    }
  return done;
}

static void
syscall_handler (struct intr_frame *f) 
{
  struct fd_entry *fe;

#ifdef VM
  /* Page faults taken by the kernel on the user's behalf need the user's
     stack pointer to tell stack growth from a bad access. */
  thread_current ()->user_esp = f->esp;
#endif

  tele_event (EV_SYSCALL, arg (f, -1));
  switch (arg (f, -1) /* the number is at esp[0] */)
    {
    case SYS_HALT:
      shutdown_power_off ();
      break;

    case SYS_EXIT:
      sys_exit ((int) arg (f, 0));
      break;

    case SYS_EXEC:
      {
        char *cmd = copy_string ((const char *) arg (f, 0));
        f->eax = process_execute (cmd);
        palloc_free_page (cmd);
        break;
      }

    case SYS_WAIT:
      f->eax = process_wait ((tid_t) arg (f, 0));
      break;

    case SYS_CREATE:
      {
        unsigned size = arg (f, 1);
        char *name = copy_string ((const char *) arg (f, 0));
        lock_acquire (&filesys_lock);
        f->eax = filesys_create (name, size);
        lock_release (&filesys_lock);
        palloc_free_page (name);
        break;
      }

    case SYS_REMOVE:
      {
        char *name = copy_string ((const char *) arg (f, 0));
        lock_acquire (&filesys_lock);
        f->eax = filesys_remove (name);
        lock_release (&filesys_lock);
        palloc_free_page (name);
        break;
      }

    case SYS_OPEN:
      f->eax = sys_open ((const char *) arg (f, 0));
      break;

    case SYS_FILESIZE:
      fe = find_fd (arg (f, 0));
      if (fe == NULL)
        f->eax = -1;
      else
        {
          lock_acquire (&filesys_lock);
          f->eax = file_length (fe->file);
          lock_release (&filesys_lock);
        }
      break;

    case SYS_READ:
      f->eax = sys_read (arg (f, 0), (void *) arg (f, 1), arg (f, 2));
      break;

    case SYS_WRITE:
      f->eax = sys_write (arg (f, 0), (const void *) arg (f, 1), arg (f, 2));
      break;

    case SYS_SEEK:
      fe = find_fd (arg (f, 0));
      if (fe != NULL)
        {
          lock_acquire (&filesys_lock);
          file_seek (fe->file, arg (f, 1));
          lock_release (&filesys_lock);
        }
      break;

    case SYS_TELL:
      fe = find_fd (arg (f, 0));
      if (fe == NULL)
        f->eax = -1;
      else
        {
          lock_acquire (&filesys_lock);
          f->eax = file_tell (fe->file);
          lock_release (&filesys_lock);
        }
      break;

    case SYS_CLOSE:
      fe = find_fd (arg (f, 0));
      if (fe != NULL)
        {
          lock_acquire (&filesys_lock);
          if (fe->dir != NULL)
            dir_close (fe->dir);
          file_close (fe->file);
          lock_release (&filesys_lock);
          list_remove (&fe->elem);
          kpool_free (KPOOL_FD, fe);
        }
      break;

    case SYS_CHDIR:
      {
        char *path = copy_string ((const char *) arg (f, 0));
        lock_acquire (&filesys_lock);
        f->eax = filesys_chdir (path);
        lock_release (&filesys_lock);
        palloc_free_page (path);
        break;
      }

    case SYS_MKDIR:
      {
        char *path = copy_string ((const char *) arg (f, 0));
        lock_acquire (&filesys_lock);
        f->eax = filesys_mkdir (path);
        lock_release (&filesys_lock);
        palloc_free_page (path);
        break;
      }

    case SYS_READDIR:
      {
        char *out = (char *) arg (f, 1);
        char name[NAME_MAX + 1];
        fe = find_fd (arg (f, 0));
        check_buffer (out, NAME_MAX + 1, true);
        if (fe == NULL || fe->dir == NULL)
          f->eax = false;
        else
          {
            lock_acquire (&filesys_lock);
            f->eax = dir_readdir (fe->dir, name);
            lock_release (&filesys_lock);
            if (f->eax)
              memcpy (out, name, strlen (name) + 1);
          }
        break;
      }

    case SYS_ISDIR:
      fe = find_fd (arg (f, 0));
      f->eax = fe != NULL && fe->dir != NULL;
      break;

    case SYS_INUMBER:
      fe = find_fd (arg (f, 0));
      if (fe == NULL)
        f->eax = -1;
      else
        {
          lock_acquire (&filesys_lock);
          f->eax = inode_get_inumber (file_get_inode (fe->file));
          lock_release (&filesys_lock);
        }
      break;

#ifdef VM
    case SYS_MMAP:
      {
        void *addr = (void *) arg (f, 1);
        fe = find_fd (arg (f, 0));
        if (fe == NULL || fe->dir != NULL)
          f->eax = -1;
        else
          f->eax = vm_mmap (fe->file, addr);
        break;
      }

    case SYS_MUNMAP:
      vm_munmap (arg (f, 0));
      break;
#endif

    case SYS_NOP:
      f->eax = 0;
      break;

    case SYS_INFO:
      f->eax = sysenter_enabled () ? 1 : 0;
      break;

    default:
      /* Anything else (and mmap without VM) is not supported. */
      sys_exit (-1);
    }
}

/** Entry from sysenter.S. */
void syscall_fast_handler (struct intr_frame *);

void
syscall_fast_handler (struct intr_frame *f)
{
  syscall_handler (f);
}
