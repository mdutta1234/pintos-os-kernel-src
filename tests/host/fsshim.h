#ifndef FSSHIM_H
#define FSSHIM_H
/* Test-side control of the in-memory disk and free map. */
#ifdef __cplusplus
extern "C" {
#endif
void shim_disk_reset (unsigned sectors);       /* new blank disk + free map */
unsigned shim_free_sectors (void);
unsigned long shim_dev_reads (void);
unsigned long shim_dev_writes (void);
void shim_clear_counters (void);
void shim_disk_read_raw (unsigned sector, void *buf);  /* bypass the cache */
#ifdef __cplusplus
}
#endif
#endif
