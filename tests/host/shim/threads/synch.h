#ifndef SHIM_SYNCH_H
#define SHIM_SYNCH_H
/* Non-recursive lock that detects re-entry (single-threaded host test). */
struct lock { int held; };
void lock_init (struct lock *);
void lock_acquire (struct lock *);
void lock_release (struct lock *);
#endif
