#include "userprog/process.h"
#include <debug.h>
#include <inttypes.h>
#include <round.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "userprog/gdt.h"
#include "userprog/pagedir.h"
#include "userprog/tss.h"
#include "filesys/directory.h"
#include "filesys/file.h"
#include "filesys/filesys.h"
#include "threads/flags.h"
#include "threads/init.h"
#include "threads/interrupt.h"
#include "threads/palloc.h"
#include "threads/malloc.h"
#include "threads/kglue.h"
#include "threads/synch.h"
#include "userprog/syscall.h"
#ifdef VM
#include "vm/page.h"
#endif
#include "userprog/argstack.h"
#include "threads/thread.h"
#include "threads/vaddr.h"

static thread_func start_process NO_RETURN;
static bool load (const char *cmdline, void (**eip) (void), void **esp);

/** Data handed from process_execute() to start_process(). */
struct exec_info
  {
    char *cmdline;
    struct child *child;
    struct dir *cwd;                    /**< Working directory the child inherits. */
  };

static void child_release (struct child *c);
static bool push_args (void **esp, char *cmdline);

/** Drops one reference to C, freeing it when none remain. */
static void
child_release (struct child *c)
{
  enum intr_level old_level = intr_disable ();
  int refs = --c->refs;
  intr_set_level (old_level);
  if (refs == 0)
    free (c);
}

/** Starts a new thread running a user program loaded from the
   command line CMDLINE ("program arg1 arg2 ...").  Returns the new
   process's thread id, or TID_ERROR if it could not be created or
   its executable could not be loaded. */
tid_t
process_execute (const char *cmdline) 
{
  struct exec_info *info;
  struct child *child;
  char name[16];
  size_t i;
  tid_t tid;

  tele_event (EV_EXEC, 0);

  info = malloc (sizeof *info);
  child = malloc (sizeof *child);
  if (info == NULL || child == NULL)
    goto fail;

  /* Copy the command line; the caller's copy may go away. */
  info->cmdline = palloc_get_page (0);
  if (info->cmdline == NULL)
    goto fail;
  strlcpy (info->cmdline, cmdline, PGSIZE);
  info->child = child;
  info->cwd = NULL;
  if (thread_current ()->cwd != NULL)
    {
      lock_acquire (&filesys_lock);
      info->cwd = dir_reopen (thread_current ()->cwd);
      lock_release (&filesys_lock);
    }

  /* Thread name is the program name only. */
  for (i = 0; cmdline[i] == ' '; i++)
    continue;
  strlcpy (name, cmdline + i, sizeof name);
  for (i = 0; name[i] != '\0' && name[i] != ' '; i++)
    continue;
  name[i] = '\0';

  child->tid = TID_ERROR;
  child->exit_status = -1;
  child->refs = 2;
  child->load_ok = false;
  sema_init (&child->loaded, 0);
  sema_init (&child->done, 0);
  list_push_back (&thread_current ()->children, &child->elem);

  tid = thread_create (name, PRI_DEFAULT, start_process, info);
  if (tid == TID_ERROR)
    {
      list_remove (&child->elem);
      if (info->cwd != NULL)
        {
          lock_acquire (&filesys_lock);
          dir_close (info->cwd);
          lock_release (&filesys_lock);
        }
      palloc_free_page (info->cmdline);
      free (info);
      free (child);
      return TID_ERROR;
    }
  child->tid = tid;

  /* Wait until the child knows whether loading worked. */
  sema_down (&child->loaded);
  if (!child->load_ok)
    {
      list_remove (&child->elem);
      child_release (child);
      return TID_ERROR;
    }
  return tid;

 fail:
  if (info != NULL && info->cmdline != NULL)
    palloc_free_page (info->cmdline);
  free (info);
  free (child);
  return TID_ERROR;
}

/** A thread function that loads a user process and starts it
   running. */
static void
start_process (void *aux)
{
  struct exec_info *info = aux;
  char *cmdline = info->cmdline;

  thread_current ()->cwd = info->cwd;
  struct child *child = info->child;
  struct intr_frame if_;
  char prog[32];
  size_t i;
  bool success;

  thread_current ()->self = child;
  free (info);

  /* The first token is the program to load. */
  for (i = 0; cmdline[i] == ' '; i++)
    continue;
  strlcpy (prog, cmdline + i, sizeof prog);
  for (i = 0; prog[i] != '\0' && prog[i] != ' '; i++)
    continue;
  prog[i] = '\0';

  /* Initialize interrupt frame and load executable. */
  memset (&if_, 0, sizeof if_);
  if_.gs = if_.fs = if_.es = if_.ds = if_.ss = SEL_UDSEG;
  if_.cs = SEL_UCSEG;
  if_.eflags = FLAG_IF | FLAG_MBS;
  success = load (prog, &if_.eip, &if_.esp);
  if (success)
    success = push_args (&if_.esp, cmdline);

  palloc_free_page (cmdline);
  child->load_ok = success;
  sema_up (&child->loaded);
  if (!success) 
    thread_exit ();

  /* Start the user process by simulating a return from an
     interrupt, implemented by intr_exit (in
     threads/intr-stubs.S).  Because intr_exit takes all of its
     arguments on the stack in the form of a `struct intr_frame',
     we just point the stack pointer (%esp) to our stack frame
     and jump to it. */
  asm volatile ("movl %0, %%esp; jmp intr_exit" : : "g" (&if_) : "memory");
  NOT_REACHED ();
}

/** Builds the initial user stack in the page just below PHYS_BASE
   (see userprog/argstack.h).  Returns false if it does not fit. */
static bool
push_args (void **esp, char *cmdline)
{
  uint32_t sp;
  uint8_t *page = (uint8_t *) PHYS_BASE - PGSIZE;

  if (!argstack_build (cmdline, page, (uintptr_t) page, PGSIZE, &sp))
    return false;
  *esp = (void *) sp;
  return true;
}

/** Waits for thread TID to die and returns its exit status.  If
   it was terminated by the kernel (i.e. killed due to an
   exception), returns -1.  If TID is invalid or if it was not a
   child of the calling process, or if process_wait() has already
   been successfully called for the given TID, returns -1
   immediately, without waiting. */
int
process_wait (tid_t child_tid) 
{
  struct thread *cur = thread_current ();
  struct list_elem *e;

  for (e = list_begin (&cur->children); e != list_end (&cur->children);
       e = list_next (e))
    {
      struct child *c = list_entry (e, struct child, elem);
      if (c->tid == child_tid)
        {
          int status;
          list_remove (e);
          sema_down (&c->done);
          status = c->exit_status;
          child_release (c);
          return status;
        }
    }
  return -1;
}

/** Free the current process's resources. */
void
process_exit (void)
{
  struct thread *cur = thread_current ();
  uint32_t *pd;

  tele_event (EV_EXIT, 0);

  /* A process killed inside a system call may still hold the lock. */
  if (lock_held_by_current_thread (&filesys_lock))
    lock_release (&filesys_lock);

  if (cur->self != NULL)
    printf ("%s: exit(%d)\n", cur->name, cur->exit_code);

#ifdef VM
  /* Write back mapped files and free every page before the executable
     (which backs some pages) is closed. */
  vm_process_destroy ();
#endif

  /* Close open files and allow writes to the executable again. */
  lock_acquire (&filesys_lock);
  while (!list_empty (&cur->fds))
    {
      struct fd_entry *fe = list_entry (list_pop_front (&cur->fds),
                                        struct fd_entry, elem);
      if (fe->dir != NULL)
        dir_close (fe->dir);
      file_close (fe->file);
      kpool_free (KPOOL_FD, fe);
    }
  if (cur->cwd != NULL)
    {
      dir_close (cur->cwd);
      cur->cwd = NULL;
    }
  if (cur->exe != NULL)
    {
      file_close (cur->exe);
      cur->exe = NULL;
    }
  lock_release (&filesys_lock);

  /* Orphan our children. */
  while (!list_empty (&cur->children))
    child_release (list_entry (list_pop_front (&cur->children),
                               struct child, elem));

  /* Tell our parent how we ended. */
  if (cur->self != NULL)
    {
      struct child *c = cur->self;
      cur->self = NULL;
      c->exit_status = cur->exit_code;
      sema_up (&c->done);
      child_release (c);
    }

  /* Destroy the current process's page directory and switch back
     to the kernel-only page directory. */
  pd = cur->pagedir;
  if (pd != NULL) 
    {
      /* Correct ordering here is crucial.  We must set
         cur->pagedir to NULL before switching page directories,
         so that a timer interrupt can't switch back to the
         process page directory.  We must activate the base page
         directory before destroying the process's page
         directory, or our active page directory will be one
         that's been freed (and cleared). */
      cur->pagedir = NULL;
      pagedir_activate (NULL);
      pagedir_destroy (pd);
    }
}

/** Sets up the CPU for running user code in the current
   thread.
   This function is called on every context switch. */
void
process_activate (void)
{
  struct thread *t = thread_current ();

  /* Activate thread's page tables. */
  pagedir_activate (t->pagedir);

  /* Set thread's kernel stack for use in processing
     interrupts. */
  tss_update ();
}

/** We load ELF binaries.  The following definitions are taken
   from the ELF specification, [ELF1], more-or-less verbatim.  */

/** ELF types.  See [ELF1] 1-2. */
typedef uint32_t Elf32_Word, Elf32_Addr, Elf32_Off;
typedef uint16_t Elf32_Half;

/** For use with ELF types in printf(). */
#define PE32Wx PRIx32   /**< Print Elf32_Word in hexadecimal. */
#define PE32Ax PRIx32   /**< Print Elf32_Addr in hexadecimal. */
#define PE32Ox PRIx32   /**< Print Elf32_Off in hexadecimal. */
#define PE32Hx PRIx16   /**< Print Elf32_Half in hexadecimal. */

/** Executable header.  See [ELF1] 1-4 to 1-8.
   This appears at the very beginning of an ELF binary. */
struct Elf32_Ehdr
  {
    unsigned char e_ident[16];
    Elf32_Half    e_type;
    Elf32_Half    e_machine;
    Elf32_Word    e_version;
    Elf32_Addr    e_entry;
    Elf32_Off     e_phoff;
    Elf32_Off     e_shoff;
    Elf32_Word    e_flags;
    Elf32_Half    e_ehsize;
    Elf32_Half    e_phentsize;
    Elf32_Half    e_phnum;
    Elf32_Half    e_shentsize;
    Elf32_Half    e_shnum;
    Elf32_Half    e_shstrndx;
  };

/** Program header.  See [ELF1] 2-2 to 2-4.
   There are e_phnum of these, starting at file offset e_phoff
   (see [ELF1] 1-6). */
struct Elf32_Phdr
  {
    Elf32_Word p_type;
    Elf32_Off  p_offset;
    Elf32_Addr p_vaddr;
    Elf32_Addr p_paddr;
    Elf32_Word p_filesz;
    Elf32_Word p_memsz;
    Elf32_Word p_flags;
    Elf32_Word p_align;
  };

/** Values for p_type.  See [ELF1] 2-3. */
#define PT_NULL    0            /**< Ignore. */
#define PT_LOAD    1            /**< Loadable segment. */
#define PT_DYNAMIC 2            /**< Dynamic linking info. */
#define PT_INTERP  3            /**< Name of dynamic loader. */
#define PT_NOTE    4            /**< Auxiliary info. */
#define PT_SHLIB   5            /**< Reserved. */
#define PT_PHDR    6            /**< Program header table. */
#define PT_STACK   0x6474e551   /**< Stack segment. */

/** Flags for p_flags.  See [ELF3] 2-3 and 2-4. */
#define PF_X 1          /**< Executable. */
#define PF_W 2          /**< Writable. */
#define PF_R 4          /**< Readable. */

static bool setup_stack (void **esp);
static bool validate_segment (const struct Elf32_Phdr *, struct file *);
static bool load_segment (struct file *file, off_t ofs, uint8_t *upage,
                          uint32_t read_bytes, uint32_t zero_bytes,
                          bool writable);

/** Loads an ELF executable from FILE_NAME into the current thread.
   Stores the executable's entry point into *EIP
   and its initial stack pointer into *ESP.
   Returns true if successful, false otherwise. */
bool
load (const char *file_name, void (**eip) (void), void **esp) 
{
  struct thread *t = thread_current ();
  struct Elf32_Ehdr ehdr;
  struct file *file = NULL;
  off_t file_ofs;
  bool success = false;
  bool locked = false;
  int i;

  /* Allocate and activate page directory. */
  t->pagedir = pagedir_create ();
  if (t->pagedir == NULL) 
    goto done;
#ifdef VM
  vm_process_init ();
#endif
  process_activate ();

  /* Open executable file.  The file system is not thread-safe on its own,
     so hold filesys_lock while we touch it (released before the stack is
     set up, because that may take the VM lock, which is ordered first). */
  lock_acquire (&filesys_lock);
  locked = true;
  file = filesys_open (file_name);
  if (file == NULL) 
    {
      printf ("load: %s: open failed\n", file_name);
      goto done; 
    }

  /* Read and verify executable header. */
  if (file_read (file, &ehdr, sizeof ehdr) != sizeof ehdr
      || memcmp (ehdr.e_ident, "\177ELF\1\1\1", 7)
      || ehdr.e_type != 2
      || ehdr.e_machine != 3
      || ehdr.e_version != 1
      || ehdr.e_phentsize != sizeof (struct Elf32_Phdr)
      || ehdr.e_phnum > 1024) 
    {
      printf ("load: %s: error loading executable\n", file_name);
      goto done; 
    }

  /* Read program headers. */
  file_ofs = ehdr.e_phoff;
  for (i = 0; i < ehdr.e_phnum; i++) 
    {
      struct Elf32_Phdr phdr;

      if (file_ofs < 0 || file_ofs > file_length (file))
        goto done;
      file_seek (file, file_ofs);

      if (file_read (file, &phdr, sizeof phdr) != sizeof phdr)
        goto done;
      file_ofs += sizeof phdr;
      switch (phdr.p_type) 
        {
        case PT_NULL:
        case PT_NOTE:
        case PT_PHDR:
        case PT_STACK:
        default:
          /* Ignore this segment. */
          break;
        case PT_DYNAMIC:
        case PT_INTERP:
        case PT_SHLIB:
          goto done;
        case PT_LOAD:
          if (validate_segment (&phdr, file)) 
            {
              bool writable = (phdr.p_flags & PF_W) != 0;
              uint32_t file_page = phdr.p_offset & ~PGMASK;
              uint32_t mem_page = phdr.p_vaddr & ~PGMASK;
              uint32_t page_offset = phdr.p_vaddr & PGMASK;
              uint32_t read_bytes, zero_bytes;
              if (phdr.p_filesz > 0)
                {
                  /* Normal segment.
                     Read initial part from disk and zero the rest. */
                  read_bytes = page_offset + phdr.p_filesz;
                  zero_bytes = (ROUND_UP (page_offset + phdr.p_memsz, PGSIZE)
                                - read_bytes);
                }
              else 
                {
                  /* Entirely zero.
                     Don't read anything from disk. */
                  read_bytes = 0;
                  zero_bytes = ROUND_UP (page_offset + phdr.p_memsz, PGSIZE);
                }
              if (!load_segment (file, file_page, (void *) mem_page,
                                 read_bytes, zero_bytes, writable))
                goto done;
            }
          else
            goto done;
          break;
        }
    }

  /* Set up stack. */
  lock_release (&filesys_lock);
  locked = false;
  if (!setup_stack (esp))
    goto done;

  /* Start address. */
  *eip = (void (*) (void)) ehdr.e_entry;

  success = true;

 done:
  /* Keep the executable open (and read-only) while we run. */
  if (!locked)
    lock_acquire (&filesys_lock);
  if (success)
    {
      file_deny_write (file);
      t->exe = file;
    }
  else if (file != NULL)
    file_close (file);
  lock_release (&filesys_lock);
  return success;
}

/** load() helpers. */

#ifndef VM
static bool install_page (void *upage, void *kpage, bool writable);
#endif

/** Checks whether PHDR describes a valid, loadable segment in
   FILE and returns true if so, false otherwise. */
static bool
validate_segment (const struct Elf32_Phdr *phdr, struct file *file) 
{
  /* p_offset and p_vaddr must have the same page offset. */
  if ((phdr->p_offset & PGMASK) != (phdr->p_vaddr & PGMASK)) 
    return false; 

  /* p_offset must point within FILE. */
  if (phdr->p_offset > (Elf32_Off) file_length (file)) 
    return false;

  /* p_memsz must be at least as big as p_filesz. */
  if (phdr->p_memsz < phdr->p_filesz) 
    return false; 

  /* The segment must not be empty. */
  if (phdr->p_memsz == 0)
    return false;
  
  /* The virtual memory region must both start and end within the
     user address space range. */
  if (!is_user_vaddr ((void *) phdr->p_vaddr))
    return false;
  if (!is_user_vaddr ((void *) (phdr->p_vaddr + phdr->p_memsz)))
    return false;

  /* The region cannot "wrap around" across the kernel virtual
     address space. */
  if (phdr->p_vaddr + phdr->p_memsz < phdr->p_vaddr)
    return false;

  /* Disallow mapping page 0.
     Not only is it a bad idea to map page 0, but if we allowed
     it then user code that passed a null pointer to system calls
     could quite likely panic the kernel by way of null pointer
     assertions in memcpy(), etc. */
  if (phdr->p_vaddr < PGSIZE)
    return false;

  /* It's okay. */
  return true;
}

/** Loads a segment starting at offset OFS in FILE at address
   UPAGE.  In total, READ_BYTES + ZERO_BYTES bytes of virtual
   memory are initialized, as follows:

        - READ_BYTES bytes at UPAGE must be read from FILE
          starting at offset OFS.

        - ZERO_BYTES bytes at UPAGE + READ_BYTES must be zeroed.

   The pages initialized by this function must be writable by the
   user process if WRITABLE is true, read-only otherwise.

   Return true if successful, false if a memory allocation error
   or disk read error occurs. */
static bool
load_segment (struct file *file, off_t ofs, uint8_t *upage,
              uint32_t read_bytes, uint32_t zero_bytes, bool writable) 
{
  ASSERT ((read_bytes + zero_bytes) % PGSIZE == 0);
  ASSERT (pg_ofs (upage) == 0);
  ASSERT (ofs % PGSIZE == 0);

#ifdef VM
  /* Lazy loading: just record where each page's contents come from; the
     page-fault handler reads it in on first access. */
  while (read_bytes > 0 || zero_bytes > 0) 
    {
      size_t page_read_bytes = read_bytes < PGSIZE ? read_bytes : PGSIZE;
      size_t page_zero_bytes = PGSIZE - page_read_bytes;

      if (!vm_add_page (upage, page_read_bytes == 0 ? SRC_ZERO : SRC_FILE,
                        writable, file, ofs, page_read_bytes))
        return false;
      read_bytes -= page_read_bytes;
      zero_bytes -= page_zero_bytes;
      ofs += page_read_bytes;
      upage += PGSIZE;
    }
  return true;
#else
  file_seek (file, ofs);
  while (read_bytes > 0 || zero_bytes > 0) 
    {
      /* Calculate how to fill this page.
         We will read PAGE_READ_BYTES bytes from FILE
         and zero the final PAGE_ZERO_BYTES bytes. */
      size_t page_read_bytes = read_bytes < PGSIZE ? read_bytes : PGSIZE;
      size_t page_zero_bytes = PGSIZE - page_read_bytes;

      /* Get a page of memory. */
      uint8_t *kpage = palloc_get_page (PAL_USER);
      if (kpage == NULL)
        return false;

      /* Load this page. */
      if (file_read (file, kpage, page_read_bytes) != (int) page_read_bytes)
        {
          palloc_free_page (kpage);
          return false; 
        }
      memset (kpage + page_read_bytes, 0, page_zero_bytes);

      /* Add the page to the process's address space. */
      if (!install_page (upage, kpage, writable)) 
        {
          palloc_free_page (kpage);
          return false; 
        }

      /* Advance. */
      read_bytes -= page_read_bytes;
      zero_bytes -= page_zero_bytes;
      upage += PGSIZE;
    }
  return true;
#endif
}

/** Create a minimal stack by mapping a zeroed page at the top of
   user virtual memory. */
static bool
setup_stack (void **esp) 
{
#ifdef VM
  /* The first stack page is created now and loaded eagerly because
     push_args() writes arguments into it before the process runs. */
  void *upage = ((uint8_t *) PHYS_BASE) - PGSIZE;

  if (!vm_add_page (upage, SRC_ZERO, true, NULL, 0, 0)
      || !vm_handle_fault (upage, true, PHYS_BASE))
    return false;
  *esp = PHYS_BASE;
  return true;
#else
  uint8_t *kpage;
  bool success = false;

  kpage = palloc_get_page (PAL_USER | PAL_ZERO);
  if (kpage != NULL) 
    {
      success = install_page (((uint8_t *) PHYS_BASE) - PGSIZE, kpage, true);
      if (success)
        *esp = PHYS_BASE;
      else
        palloc_free_page (kpage);
    }
  return success;
#endif
}

#ifndef VM
/** Adds a mapping from user virtual address UPAGE to kernel
   virtual address KPAGE to the page table.
   If WRITABLE is true, the user process may modify the page;
   otherwise, it is read-only.
   UPAGE must not already be mapped.
   KPAGE should probably be a page obtained from the user pool
   with palloc_get_page().
   Returns true on success, false if UPAGE is already mapped or
   if memory allocation fails. */
static bool
install_page (void *upage, void *kpage, bool writable)
{
  struct thread *t = thread_current ();

  /* Verify that there's not already a page at that virtual
     address, then map our page there. */
  return (pagedir_get_page (t->pagedir, upage) == NULL
          && pagedir_set_page (t->pagedir, upage, kpage, writable));
}
#endif
