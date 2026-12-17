#ifndef USERPROG_PROCESS_H
#define USERPROG_PROCESS_H

#include "threads/thread.h"
#include "threads/synch.h"

/** Exit information shared between a process and its parent.
   Freed when both sides have released their reference. */
struct child
  {
    tid_t tid;
    int exit_status;
    int refs;                   /**< 2 while parent and child both live. */
    bool load_ok;
    struct semaphore loaded;    /**< Upped once loading finished. */
    struct semaphore done;      /**< Upped when the process exits. */
    struct list_elem elem;
  };

/** An open file in a process's descriptor table. */
struct fd_entry
  {
    int fd;
    struct file *file;
    struct dir *dir;                    /**< Non-NULL if FILE is a directory. */
    struct list_elem elem;
  };

tid_t process_execute (const char *file_name);
int process_wait (tid_t);
void process_exit (void);
void process_activate (void);

#endif /**< userprog/process.h */
