#ifndef SHIM_BLOCK_H
#define SHIM_BLOCK_H
#include <stdint.h>
#define BLOCK_SECTOR_SIZE 512
typedef uint32_t block_sector_t;
struct block;
block_sector_t block_size (struct block *);
void block_read (struct block *, block_sector_t, void *);
void block_write (struct block *, block_sector_t, const void *);
#endif
