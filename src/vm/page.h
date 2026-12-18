#ifndef VM_PAGE_H
#define VM_PAGE_H

/* Virtual memory: per-process supplemental page table (SPT), demand
   paging, stack growth, memory-mapped files.

   Every user page a process may touch has a `struct page` in its SPT.
   A page's contents come from SRC when it is not in memory:
     SRC_ZERO  all zeros (bss, stack, anonymous)
     SRC_FILE  read_bytes from an executable, rest zero (private)
     SRC_MMAP  read_bytes from a mapped file, rest zero (shared)
   A private page that was modified is evicted to swap; a clean one is
   simply dropped and re-read.  A modified mmap page is written back to its
   file.

   One global lock, vm_lock, protects the frame table, swap and every
   page's location fields.  Lock order: vm_lock, then filesys_lock. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <hash.h>
#include <list.h>
#include "filesys/off_t.h"

struct file;
struct frame;
struct thread;

#define VM_STACK_MAX (8 * 1024 * 1024)

enum page_src { SRC_ZERO, SRC_FILE, SRC_MMAP };
enum page_loc { LOC_NONE, LOC_FRAME, LOC_SWAP };

struct page
  {
    struct hash_elem elem;
    void *upage;                /**< Page-aligned user address. */
    enum page_src src;
    enum page_loc loc;
    bool writable;
    struct file *file;          /**< SRC_FILE / SRC_MMAP. */
    off_t ofs;
    uint32_t read_bytes;        /**< Rest of the page is zero. */
    size_t swap_slot;           /**< Valid when loc == LOC_SWAP. */
    struct frame *frame;        /**< Valid when loc == LOC_FRAME. */
    struct thread *owner;
  };

struct mmap_region
  {
    int id;
    struct file *file;          /**< Our own reference to the file. */
    uint8_t *base;
    size_t pages;
    struct list_elem elem;
  };

void vm_init (void);
void vm_process_init (void);
void vm_process_destroy (void);

/** Records a page that will be loaded on first access.  Returns false if
   UPAGE is already in the table or memory ran out. */
bool vm_add_page (void *upage, enum page_src src, bool writable,
                  struct file *file, off_t ofs, uint32_t read_bytes);

/** Is an access at ADDR legal for the process (without loading it)?  ESP
   is the user stack pointer, used to recognise stack growth. */
bool vm_valid_access (const void *addr, bool write, const void *esp);

/** Page-fault handler: brings the page containing ADDR into memory.
   Returns false if the access is illegal. */
bool vm_handle_fault (const void *addr, bool write, const void *esp);

/** Loads the page at ADDR (if needed) and pins it so it cannot be
   evicted, until vm_unpin().  Returns false if the access is illegal. */
bool vm_pin (const void *addr, bool write);
void vm_unpin (const void *addr);

/** Maps FILE (reopened) at ADDR; returns the mapping id or -1. */
int vm_mmap (struct file *file, void *addr);
void vm_munmap (int id);

#endif /* vm/page.h */
