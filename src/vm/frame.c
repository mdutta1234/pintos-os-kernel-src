#include "vm/frame.h"
#include <debug.h>
#include <stdint.h>
#include "threads/kglue.h"
#include "threads/malloc.h"
#include "threads/palloc.h"
#include "threads/thread.h"
#include "threads/vaddr.h"
#include "userprog/pagedir.h"
#include "vm/clock.h"
#include "vm/page.h"
#include "vm/swap.h"

/* One entry per page of the user pool, indexed by physical position. */
static struct frame *frames;
static size_t frame_cnt;
static uint8_t *pool_base;
static size_t hand;

void page_evicted (struct page *page, void *kpage, bool dirty);

void
frame_init (void)
{
  frame_cnt = palloc_user_page_cnt ();
  pool_base = palloc_user_base ();
  frames = calloc (frame_cnt, sizeof *frames);
  if (frames == NULL)
    PANIC ("frame table allocation failed");
}

static bool
can_evict (size_t slot, void *aux UNUSED)
{
  return frames[slot].page != NULL && frames[slot].pin_cnt == 0;
}

/* Reads and clears the accessed bit of the user mapping. */
static bool
test_and_clear_accessed (size_t slot, void *aux UNUSED)
{
  struct page *p = frames[slot].page;
  uint32_t *pd = p->owner->pagedir;
  bool a = pagedir_is_accessed (pd, p->upage);

  if (a)
    pagedir_set_accessed (pd, p->upage, false);
  return a;
}

/* Frees one frame by moving its page to swap or its file.  Returns false
   if every frame is pinned. */
static bool
evict_one (void)
{
  long slot = clock_pick (frame_cnt, &hand, can_evict,
                          test_and_clear_accessed, NULL);
  struct frame *f;
  struct page *p;
  bool dirty;

  if (slot < 0)
    return false;
  f = &frames[slot];
  p = f->page;

  /* Unmap first so the owner can no longer change the page, then read
     the dirty bit (which survives clearing the present bit). */
  pagedir_clear_page (p->owner->pagedir, p->upage);
  dirty = pagedir_is_dirty (p->owner->pagedir, p->upage);
  tele_event (EV_EVICT, dirty);
  page_evicted (p, f->kpage, dirty);
  frame_release (f);
  return true;
}

struct frame *
frame_alloc (struct page *page)
{
  void *kpage = palloc_get_page (PAL_USER);
  struct frame *f;

  if (kpage == NULL)
    {
      if (!evict_one ())
        return NULL;
      kpage = palloc_get_page (PAL_USER);
      if (kpage == NULL)
        return NULL;
    }
  f = &frames[((uint8_t *) kpage - pool_base) / PGSIZE];
  ASSERT (f->page == NULL);
  f->kpage = kpage;
  f->page = page;
  f->pin_cnt = 1;
  page->frame = f;
  return f;
}

void
frame_release (struct frame *f)
{
  void *kpage = f->kpage;

  if (f->page != NULL)
    f->page->frame = NULL;
  f->page = NULL;
  f->kpage = NULL;
  f->pin_cnt = 0;
  palloc_free_page (kpage);
}
