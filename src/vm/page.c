#include "vm/page.h"
#include <debug.h>
#include <string.h>
#include "filesys/file.h"
#include "threads/kglue.h"
#include "threads/malloc.h"
#include "threads/synch.h"
#include "threads/thread.h"
#include "threads/vaddr.h"
#include "userprog/pagedir.h"
#include "userprog/syscall.h"
#include "vm/frame.h"
#include "vm/stack-policy.h"
#include "vm/swap.h"

static struct lock vm_lock;

void page_evicted (struct page *page, void *kpage, bool dirty);

void
vm_init (void)
{
  lock_init (&vm_lock);
  frame_init ();
}

/* ---- the supplemental page table ---- */

static unsigned
page_hash (const struct hash_elem *e, void *aux UNUSED)
{
  return hash_int ((int) hash_entry (e, struct page, elem)->upage);
}

static bool
page_less (const struct hash_elem *a, const struct hash_elem *b,
           void *aux UNUSED)
{
  return hash_entry (a, struct page, elem)->upage
         < hash_entry (b, struct page, elem)->upage;
}

void
vm_process_init (void)
{
  struct thread *t = thread_current ();

  if (!hash_init (&t->spt, page_hash, page_less, NULL))
    PANIC ("supplemental page table allocation failed");
  list_init (&t->mmaps);
  t->next_mapid = 1;
  t->user_esp = PHYS_BASE;
  t->spt_ready = true;
}

static struct page *
spt_find (const void *upage)
{
  struct thread *t = thread_current ();
  struct page key;
  struct hash_elem *e;

  if (!t->spt_ready)
    return NULL;
  key.upage = pg_round_down (upage);
  e = hash_find (&t->spt, &key.elem);
  return e != NULL ? hash_entry (e, struct page, elem) : NULL;
}

bool
vm_add_page (void *upage, enum page_src src, bool writable,
             struct file *file, off_t ofs, uint32_t read_bytes)
{
  struct thread *t = thread_current ();
  struct page *p = kpool_alloc (KPOOL_PAGE);

  if (p == NULL)
    return false;
  p->upage = upage;
  p->src = src;
  p->loc = LOC_NONE;
  p->writable = writable;
  p->file = file;
  p->ofs = ofs;
  p->read_bytes = read_bytes;
  p->swap_slot = SWAP_NONE;
  p->frame = NULL;
  p->owner = t;
  if (hash_insert (&t->spt, &p->elem) != NULL)
    {
      kpool_free (KPOOL_PAGE, p);
      return false;
    }
  return true;
}

/* ---- file access that tolerates already holding filesys_lock ---- */

static void
fs_enter (bool *took)
{
  *took = !lock_held_by_current_thread (&filesys_lock);
  if (*took)
    lock_acquire (&filesys_lock);
}

static void
fs_leave (bool took)
{
  if (took)
    lock_release (&filesys_lock);
}

/* ---- moving pages in and out of memory (vm_lock held) ---- */

/* Fills KPAGE with PAGE's contents.  Returns false on a file error. */
static bool
fill_frame (struct page *p, void *kpage)
{
  bool took;

  if (p->loc == LOC_SWAP)
    {
      swap_in (p->swap_slot, kpage);
      swap_free (p->swap_slot);
      p->swap_slot = SWAP_NONE;
      return true;
    }
  if (p->src == SRC_ZERO || p->read_bytes == 0)
    {
      memset (kpage, 0, PGSIZE);
      return true;
    }
  fs_enter (&took);
  off_t n = file_read_at (p->file, kpage, p->read_bytes, p->ofs);
  fs_leave (took);
  if (n != (off_t) p->read_bytes)
    return false;
  memset ((uint8_t *) kpage + p->read_bytes, 0, PGSIZE - p->read_bytes);
  return true;
}

/* Brings P into memory and maps it.  With KEEP_PIN the frame stays
   pinned.  Returns false if memory or the file failed. */
static bool
load_page (struct page *p, bool keep_pin)
{
  struct thread *t = thread_current ();
  bool from_swap = p->loc == LOC_SWAP;
  struct frame *f = frame_alloc (p);

  if (f == NULL)
    return false;
  if (!fill_frame (p, f->kpage)
      || !pagedir_set_page (t->pagedir, p->upage, f->kpage, p->writable))
    {
      frame_release (f);
      return false;
    }
  /* A page that came from swap has no other copy: make sure it is
     written out again even if the process only reads it. */
  if (from_swap)
    pagedir_set_dirty (t->pagedir, p->upage, true);
  pagedir_set_accessed (t->pagedir, p->upage, true);
  p->loc = LOC_FRAME;
  if (!keep_pin)
    f->pin_cnt--;
  return true;
}

/* Called by the frame table after it unmapped P to reuse its frame. */
void
page_evicted (struct page *p, void *kpage, bool dirty)
{
  bool took;

  if (p->src == SRC_MMAP)
    {
      if (dirty)
        {
          fs_enter (&took);
          file_write_at (p->file, kpage, p->read_bytes, p->ofs);
          fs_leave (took);
        }
      p->loc = LOC_NONE;
      return;
    }
  if (dirty)
    {
      size_t slot = swap_out (kpage);
      if (slot == SWAP_NONE)
        PANIC ("out of swap space");
      p->swap_slot = slot;
      p->loc = LOC_SWAP;
    }
  else
    p->loc = LOC_NONE;          /* re-read from file / zero-fill later */
}

/* ---- faults ---- */

bool
vm_valid_access (const void *addr, bool write, const void *esp)
{
  struct page *p;

  if (addr == NULL || !is_user_vaddr (addr))
    return false;
  p = spt_find (addr);
  if (p != NULL)
    return !write || p->writable;
  return vm_stack_access_ok ((uintptr_t) addr, (uintptr_t) esp,
                             (uintptr_t) PHYS_BASE, VM_STACK_MAX);
}

/* Finds the page for ADDR, creating a stack page if ADDR is stack growth.
   Returns NULL if the access is illegal. */
static struct page *
page_for_access (const void *addr, bool write, const void *esp)
{
  struct page *p;

  if (addr == NULL || !is_user_vaddr (addr))
    return NULL;
  p = spt_find (addr);
  if (p == NULL)
    {
      if (!vm_stack_access_ok ((uintptr_t) addr, (uintptr_t) esp,
                               (uintptr_t) PHYS_BASE, VM_STACK_MAX))
        return NULL;
      if (!vm_add_page (pg_round_down (addr), SRC_ZERO, true, NULL, 0, 0))
        return NULL;
      p = spt_find (addr);
    }
  if (write && !p->writable)
    return NULL;
  return p;
}

bool
vm_handle_fault (const void *addr, bool write, const void *esp)
{
  struct page *p;
  bool ok;

  if (!thread_current ()->spt_ready)
    return false;
  lock_acquire (&vm_lock);
  p = page_for_access (addr, write, esp);
  if (p == NULL)
    ok = false;
  else if (p->loc == LOC_FRAME)
    ok = true;                  /* someone else already brought it in */
  else
    ok = load_page (p, false);
  lock_release (&vm_lock);
  return ok;
}

bool
vm_pin (const void *addr, bool write)
{
  struct thread *t = thread_current ();
  struct page *p;
  bool ok;

  if (!t->spt_ready)
    return false;
  lock_acquire (&vm_lock);
  p = page_for_access (addr, write, t->user_esp);
  if (p == NULL)
    ok = false;
  else if (p->loc == LOC_FRAME)
    {
      p->frame->pin_cnt++;
      ok = true;
    }
  else
    ok = load_page (p, true);
  lock_release (&vm_lock);
  return ok;
}

void
vm_unpin (const void *addr)
{
  struct page *p;

  lock_acquire (&vm_lock);
  p = spt_find (addr);
  if (p != NULL && p->loc == LOC_FRAME && p->frame->pin_cnt > 0)
    p->frame->pin_cnt--;
  lock_release (&vm_lock);
}

/* ---- memory-mapped files ---- */

/* Removes P from the process: writes it back if needed, frees its frame
   or swap slot.  vm_lock held. */
static void
drop_page (struct page *p)
{
  struct thread *t = thread_current ();

  if (p->loc == LOC_FRAME)
    {
      bool took;
      if (p->src == SRC_MMAP && pagedir_is_dirty (t->pagedir, p->upage))
        {
          fs_enter (&took);
          file_write_at (p->file, p->frame->kpage, p->read_bytes, p->ofs);
          fs_leave (took);
        }
      pagedir_clear_page (t->pagedir, p->upage);
      frame_release (p->frame);
    }
  else if (p->loc == LOC_SWAP)
    swap_free (p->swap_slot);
  hash_delete (&t->spt, &p->elem);
  kpool_free (KPOOL_PAGE, p);
}

static void
unmap_region (struct mmap_region *m)
{
  size_t i;
  bool took;

  for (i = 0; i < m->pages; i++)
    {
      struct page *p = spt_find (m->base + i * PGSIZE);
      if (p != NULL)
        drop_page (p);
    }
  fs_enter (&took);
  file_close (m->file);
  fs_leave (took);
  list_remove (&m->elem);
  free (m);
}

int
vm_mmap (struct file *file, void *addr)
{
  struct thread *t = thread_current ();
  struct mmap_region *m;
  off_t len, ofs;
  size_t pages, i;
  bool took;
  int id = -1;

  if (addr == NULL || pg_ofs (addr) != 0 || !is_user_vaddr (addr))
    return -1;
  fs_enter (&took);
  len = file_length (file);
  fs_leave (took);
  if (len <= 0)
    return -1;
  pages = ((size_t) len + PGSIZE - 1) / PGSIZE;
  if ((uintptr_t) addr + pages * PGSIZE > (uintptr_t) PHYS_BASE - VM_STACK_MAX
      || (uintptr_t) addr + pages * PGSIZE < (uintptr_t) addr)
    return -1;

  lock_acquire (&vm_lock);
  for (i = 0; i < pages; i++)
    if (spt_find ((uint8_t *) addr + i * PGSIZE) != NULL)
      goto done;                /* overlaps something already mapped */

  m = malloc (sizeof *m);
  if (m == NULL)
    goto done;
  fs_enter (&took);
  m->file = file_reopen (file);
  fs_leave (took);
  if (m->file == NULL)
    {
      free (m);
      goto done;
    }
  m->base = addr;
  m->pages = 0;
  m->id = t->next_mapid++;
  list_push_back (&t->mmaps, &m->elem);
  for (i = 0, ofs = 0; i < pages; i++, ofs += PGSIZE)
    {
      uint32_t rb = (uint32_t) (len - ofs) < PGSIZE ? (uint32_t) (len - ofs)
                                                    : PGSIZE;
      if (!vm_add_page ((uint8_t *) addr + i * PGSIZE, SRC_MMAP, true,
                        m->file, ofs, rb))
        {
          unmap_region (m);
          goto done;
        }
      m->pages++;
    }
  id = m->id;
 done:
  lock_release (&vm_lock);
  return id;
}

void
vm_munmap (int id)
{
  struct thread *t = thread_current ();
  struct list_elem *e;

  if (!t->spt_ready)
    return;
  lock_acquire (&vm_lock);
  for (e = list_begin (&t->mmaps); e != list_end (&t->mmaps);
       e = list_next (e))
    {
      struct mmap_region *m = list_entry (e, struct mmap_region, elem);
      if (m->id == id)
        {
          unmap_region (m);
          break;
        }
    }
  lock_release (&vm_lock);
}

static void
destroy_page (struct hash_elem *e, void *aux UNUSED)
{
  struct page *p = hash_entry (e, struct page, elem);
  struct thread *t = thread_current ();

  if (p->loc == LOC_FRAME)
    {
      pagedir_clear_page (t->pagedir, p->upage);
      frame_release (p->frame);
    }
  else if (p->loc == LOC_SWAP)
    swap_free (p->swap_slot);
  kpool_free (KPOOL_PAGE, p);
}

void
vm_process_destroy (void)
{
  struct thread *t = thread_current ();

  if (!t->spt_ready)
    return;
  lock_acquire (&vm_lock);
  while (!list_empty (&t->mmaps))
    unmap_region (list_entry (list_front (&t->mmaps), struct mmap_region,
                              elem));
  hash_destroy (&t->spt, destroy_page);
  t->spt_ready = false;
  lock_release (&vm_lock);
}
