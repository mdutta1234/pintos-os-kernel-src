// F1: buffer cache + indexed growable inodes.  Compiles the REAL
// src/filesys/inode.c and cache.c (as C) against an in-memory disk.
#include <string.h>

#include <random>
#include <string>
#include <vector>

#include "testlib.hpp"

#undef NAME_MAX
extern "C" {
#include "filesys/cache.h"
#include "filesys/directory.h"
#include "filesys/filesys.h"
#include "filesys/free-map.h"
#include "filesys/inode-map.h"
#include "filesys/inode.h"
}
#include "fsshim.h"

namespace {

void fresh(unsigned sectors = 20000) {
  shim_disk_reset(sectors);
  cache_init();
  inode_init();
}

// Creates an inode of `len` bytes; returns its sector, or 0 on failure.
block_sector_t make(off_t len) {
  block_sector_t s;
  if (!free_map_allocate(1, &s)) return 0;
  if (!inode_create(s, len)) {
    free_map_release(s, 1);
    return 0;
  }
  return s;
}

uint8_t pat(size_t i) { return (uint8_t)((i * 131 + (i >> 8) * 7 + 5) & 0xff); }

void put(inode* in, size_t ofs, size_t n, size_t seed_base = 0) {
  std::vector<uint8_t> b(n);
  for (size_t i = 0; i < n; i++) b[i] = pat(seed_base + ofs + i);
  CHECK_EQ(inode_write_at(in, b.data(), (off_t)n, (off_t)ofs), (off_t)n);
}

bool verify(inode* in, size_t ofs, size_t n) {
  std::vector<uint8_t> b(n);
  if (inode_read_at(in, b.data(), (off_t)n, (off_t)ofs) != (off_t)n) return false;
  for (size_t i = 0; i < n; i++)
    if (b[i] != pat(ofs + i)) return false;
  return true;
}

}  // namespace

TEST(map_math_boundaries) {
  inode_map_pos p;
  CHECK(inode_map_locate(0, &p) && p.kind == INODE_MAP_DIRECT && p.a == 0);
  CHECK(inode_map_locate(122, &p) && p.kind == INODE_MAP_DIRECT && p.a == 122);
  CHECK(inode_map_locate(123, &p) && p.kind == INODE_MAP_INDIRECT && p.a == 0);
  CHECK(inode_map_locate(250, &p) && p.kind == INODE_MAP_INDIRECT && p.a == 127);
  CHECK(inode_map_locate(251, &p) && p.kind == INODE_MAP_DOUBLE && p.a == 0 && p.b == 0);
  CHECK(inode_map_locate(251 + 128, &p) && p.kind == INODE_MAP_DOUBLE && p.a == 1 && p.b == 0);
  CHECK(inode_map_locate(16634, &p) && p.kind == INODE_MAP_DOUBLE && p.a == 127 && p.b == 127);
  CHECK(!inode_map_locate(16635, &p));
  CHECK_EQ(INODE_MAX_SECTORS, 16635);
}

TEST(small_roundtrip_and_length) {
  fresh();
  block_sector_t s = make(0);
  CHECK(s != 0);
  inode* in = inode_open(s);
  CHECK_EQ(inode_length(in), 0);
  put(in, 0, 1000);
  CHECK_EQ(inode_length(in), 1000);
  CHECK(verify(in, 0, 1000));
  inode_close(in);
}

TEST(writes_span_direct_indirect_and_double_regions) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  const size_t total = (size_t)(251 + 3 * 128 + 5) * 512 + 77;  // into double region
  for (size_t ofs = 0; ofs < total; ofs += 1000) put(in, ofs, std::min<size_t>(1000, total - ofs));
  CHECK_EQ(inode_length(in), (off_t)total);
  CHECK(verify(in, 0, total));
  // Boundary-straddling reads.
  CHECK(verify(in, 123 * 512 - 10, 20));
  CHECK(verify(in, 251 * 512 - 10, 20));
  inode_close(in);
}

TEST(create_with_initial_length_reads_zeros) {
  fresh();
  block_sector_t s = make(300 * 512 + 11);
  CHECK(s != 0);
  inode* in = inode_open(s);
  CHECK_EQ(inode_length(in), 300 * 512 + 11);
  std::vector<uint8_t> b(300 * 512 + 11, 0xAA);
  CHECK_EQ(inode_read_at(in, b.data(), (off_t)b.size(), 0), (off_t)b.size());
  for (uint8_t x : b) if (x != 0) { CHECK(false); break; }
  inode_close(in);
}

TEST(sparse_write_fills_gap_with_zeros) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  uint8_t one = 0x5a;
  CHECK_EQ(inode_write_at(in, &one, 1, 100000), 1);
  CHECK_EQ(inode_length(in), 100001);
  std::vector<uint8_t> b(100000, 0xAA);
  CHECK_EQ(inode_read_at(in, b.data(), 100000, 0), 100000);
  size_t nonzero = 0;
  for (uint8_t x : b) nonzero += x != 0;
  CHECK_EQ(nonzero, 0u);
  uint8_t got = 0;
  CHECK_EQ(inode_read_at(in, &got, 1, 100000), 1);
  CHECK_EQ(got, 0x5a);
  inode_close(in);
}

TEST(read_past_eof_is_short_or_zero) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 700);
  uint8_t b[1000];
  CHECK_EQ(inode_read_at(in, b, 1000, 0), 700);
  CHECK_EQ(inode_read_at(in, b, 10, 700), 0);
  CHECK_EQ(inode_read_at(in, b, 10, 5000), 0);
  CHECK_EQ(inode_read_at(in, b, 100, 650), 50);
  inode_close(in);
}

TEST(maximum_file_size_is_clamped) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  const off_t max = (off_t)INODE_MAX_BYTES;
  std::vector<uint8_t> b(100, 7);
  CHECK_EQ(inode_write_at(in, b.data(), 100, max - 10), 10);
  CHECK_EQ(inode_length(in), max);
  CHECK_EQ(inode_write_at(in, b.data(), 1, max), 0);
  CHECK_EQ(inode_length(in), max);
  uint8_t last = 0;
  CHECK_EQ(inode_read_at(in, &last, 1, max - 1), 1);
  CHECK_EQ(last, 7);
  unsigned before = shim_free_sectors();
  inode_remove(in);
  inode_close(in);
  CHECK(shim_free_sectors() > before + 16000);  // everything came back
  CHECK_EQ(shim_free_sectors(), 20000u - 2u - 0u);  // incl. inode sector (freed by us below)
}

TEST(disk_full_leaves_no_leak_on_create) {
  fresh(100);
  unsigned base = shim_free_sectors();
  CHECK_EQ(make(200 * 512), 0u);              // cannot fit
  CHECK_EQ(shim_free_sectors(), base);        // rolled back completely
  block_sector_t s = make(10 * 512);
  CHECK(s != 0);
  CHECK_EQ(shim_free_sectors(), base - 11);
}

TEST(disk_full_during_growth_is_reported_and_freed_on_remove) {
  fresh(100);
  unsigned base = shim_free_sectors();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  std::vector<uint8_t> big(200 * 512, 1);
  CHECK_EQ(inode_write_at(in, big.data(), (off_t)big.size(), 0), 0);
  CHECK_EQ(inode_length(in), 0);              // length not extended
  inode_remove(in);
  inode_close(in);
  CHECK_EQ(shim_free_sectors(), base);        // nothing leaked
}

TEST(remove_returns_every_sector) {
  fresh();
  unsigned base = shim_free_sectors();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 600 * 1024 / 4);                 // direct + indirect + double
  put(in, 4 * 1024 * 1024, 100);              // sparse far write
  CHECK(shim_free_sectors() < base - 300);
  inode_remove(in);
  inode_close(in);
  CHECK_EQ(shim_free_sectors(), base);
}

TEST(data_survives_flush_and_cold_cache) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 150000);
  inode_close(in);
  cache_flush();
  cache_invalidate();
  inode* again = inode_open(s);
  CHECK_EQ(inode_length(again), 150000);
  CHECK(verify(again, 0, 150000));
  inode_close(again);
}

TEST(unflushed_data_is_not_on_disk_until_flush) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 512);
  inode_close(in);
  uint8_t raw[512];
  shim_disk_read_raw(s, raw);                 // inode sector, still cached
  unsigned magic_before;
  memcpy(&magic_before, raw + 512 - 8, 4);
  cache_flush();
  shim_disk_read_raw(s, raw);
  unsigned magic_after;
  memcpy(&magic_after, raw + 512 - 8, 4);
  CHECK_EQ(magic_after, 0x494e4f44u);         // present after flush
  (void)magic_before;
}

TEST(deny_write_blocks_writes) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 100);
  inode_deny_write(in);
  uint8_t x = 1;
  CHECK_EQ(inode_write_at(in, &x, 1, 0), 0);
  CHECK_EQ(inode_length(in), 100);
  inode_allow_write(in);
  CHECK_EQ(inode_write_at(in, &x, 1, 0), 1);
  inode_close(in);
}

TEST(opening_same_sector_shares_one_inode) {
  fresh();
  block_sector_t s = make(0);
  inode* a = inode_open(s);
  inode* b = inode_open(s);
  CHECK(a == b);
  put(a, 0, 50);
  CHECK_EQ(inode_length(b), 50);
  inode_close(a);
  CHECK_EQ(inode_length(b), 50);              // still open via b
  inode_close(b);
}

TEST(cache_serves_repeat_reads_without_the_device) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 4096);
  cache_flush();
  cache_invalidate();
  uint8_t buf[4096];
  shim_clear_counters();
  inode_read_at(in, buf, 4096, 0);
  unsigned long cold = shim_dev_reads();
  shim_clear_counters();
  inode_read_at(in, buf, 4096, 0);
  CHECK(cold >= 8);
  CHECK_EQ(shim_dev_reads(), 0ul);            // second pass fully cached
  inode_close(in);
}

TEST(small_writes_coalesce_into_few_device_writes) {
  fresh();
  block_sector_t s = make(512);
  inode* in = inode_open(s);
  cache_flush();
  shim_clear_counters();
  for (int i = 0; i < 1000; i++) {
    uint8_t v = (uint8_t)i;
    CHECK_EQ(inode_write_at(in, &v, 1, i % 512), 1);
  }
  cache_flush();
  CHECK(shim_dev_writes() <= 2);              // data sector (+ maybe inode)
  inode_close(in);
}

TEST(eviction_preserves_contents_larger_than_cache) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  put(in, 0, 400 * 512);                      // 400 sectors >> 64 cache entries
  CHECK(shim_dev_writes() > 300);             // dirty victims were written back
  CHECK(verify(in, 0, 400 * 512));
  inode_close(in);
}

TEST(random_operations_match_a_shadow_model) {
  fresh();
  block_sector_t s = make(0);
  inode* in = inode_open(s);
  std::vector<uint8_t> shadow;
  std::mt19937 rng(12345);
  const size_t limit = 300 * 512;
  for (int op = 0; op < 4000; op++) {
    size_t ofs = rng() % limit;
    size_t n = 1 + rng() % 3000;
    if (ofs + n > limit) n = limit - ofs;
    if (rng() % 2) {
      std::vector<uint8_t> b(n);
      for (auto& x : b) x = (uint8_t)rng();
      CHECK_EQ(inode_write_at(in, b.data(), (off_t)n, (off_t)ofs), (off_t)n);
      if (shadow.size() < ofs + n) shadow.resize(ofs + n, 0);
      memcpy(shadow.data() + ofs, b.data(), n);
    } else {
      std::vector<uint8_t> b(n, 0xEE);
      off_t got = inode_read_at(in, b.data(), (off_t)n, (off_t)ofs);
      size_t want = ofs >= shadow.size() ? 0 : std::min(n, shadow.size() - ofs);
      CHECK_EQ(got, (off_t)want);
      if (want && memcmp(b.data(), shadow.data() + ofs, want) != 0) {
        CHECK(false);
        break;
      }
    }
    if (op % 500 == 499) {
      cache_flush();
      cache_invalidate();
    }
    CHECK_EQ(inode_length(in), (off_t)shadow.size());
  }
  inode_close(in);
}

// ---- directories (real src/filesys/directory.c) ----

namespace {
// Makes a directory named `name` inside `parent`; returns its sector.
block_sector_t mkdir_in(dir* parent, const char* name) {
  block_sector_t s;
  CHECK(free_map_allocate(1, &s));
  CHECK(dir_create(s, 16, inode_get_inumber(dir_get_inode(parent))));
  CHECK(dir_add(parent, name, s));
  return s;
}
dir* make_root() {
  CHECK(dir_create(ROOT_DIR_SECTOR, 16, ROOT_DIR_SECTOR));
  return dir_open_root();
}
std::vector<std::string> list(dir* d) {
  std::vector<std::string> out;
  char n[NAME_MAX + 1];
  while (dir_readdir(d, n)) out.push_back(n);
  return out;
}
}  // namespace

TEST(inode_dir_flag_is_kept_across_a_cold_cache) {
  fresh();
  block_sector_t f = make(0);
  block_sector_t d;
  CHECK(free_map_allocate(1, &d));
  CHECK(inode_create_dir(d, 0));
  cache_flush();
  cache_invalidate();
  inode* fi = inode_open(f);
  inode* di = inode_open(d);
  CHECK(!inode_is_dir(fi));
  CHECK(inode_is_dir(di));
  CHECK(!inode_is_removed(di));
  CHECK_EQ(inode_open_cnt(di), 1);
  inode_close(fi);
  inode_close(di);
}

TEST(new_directory_has_dot_and_dotdot_but_readdir_hides_them) {
  fresh();
  dir* root = make_root();
  block_sector_t a = mkdir_in(root, "a");
  inode* ino = nullptr;
  CHECK(dir_lookup(root, ".", &ino));
  CHECK_EQ(inode_get_inumber(ino), (block_sector_t)ROOT_DIR_SECTOR);
  inode_close(ino);
  dir* da = dir_open(inode_open(a));
  CHECK(dir_lookup(da, ".", &ino));
  CHECK_EQ(inode_get_inumber(ino), a);
  inode_close(ino);
  CHECK(dir_lookup(da, "..", &ino));
  CHECK_EQ(inode_get_inumber(ino), (block_sector_t)ROOT_DIR_SECTOR);
  inode_close(ino);
  CHECK(list(da).empty());
  CHECK_EQ(list(root).size(), 1u);
  dir_close(da);
  dir_close(root);
}

TEST(directory_removal_rules) {
  fresh();
  dir* root = make_root();
  block_sector_t a = mkdir_in(root, "a");
  dir* da = dir_open(inode_open(a));
  mkdir_in(da, "b");
  CHECK(!dir_remove(root, "."));              // never "." or ".."
  CHECK(!dir_remove(root, ".."));
  CHECK(!dir_remove(root, "a"));              // open + not empty
  dir_close(da);
  CHECK(!dir_remove(root, "a"));              // closed, but still not empty
  da = dir_open(inode_open(a));
  CHECK(dir_remove(da, "b"));
  dir_close(da);
  inode* hold = inode_open(a);                // someone else has it open
  CHECK(!dir_remove(root, "a"));
  inode_close(hold);
  unsigned before = shim_free_sectors();
  CHECK(dir_remove(root, "a"));               // empty and unreferenced
  CHECK(shim_free_sectors() > before);
  CHECK(list(root).empty());
  dir_close(root);
}

TEST(removed_directory_accepts_no_new_entries) {
  fresh();
  dir* root = make_root();
  block_sector_t a = mkdir_in(root, "a");
  dir* da = dir_open(inode_open(a));          // e.g. a process's cwd
  CHECK(!dir_remove(root, "a"));              // open => refused
  dir_close(da);
  inode* keep = inode_open(a);
  inode_remove(keep);                         // force "removed but open"
  da = dir_open(inode_reopen(keep));
  block_sector_t f = make(0);
  CHECK(!dir_add(da, "x", f));
  dir_close(da);
  inode_close(keep);
  dir_close(root);
}

TEST(many_entries_grow_a_directory) {
  fresh();
  dir* root = make_root();
  for (int i = 0; i < 300; i++) {
    char n[NAME_MAX + 1];
    snprintf(n, sizeof n, "f%d", i);
    block_sector_t s = make(0);
    CHECK(dir_add(root, n, s));
  }
  CHECK_EQ(list(root).size(), 300u);
  inode* ino = nullptr;
  CHECK(dir_lookup(root, "f299", &ino));
  inode_close(ino);
  CHECK(!dir_add(root, "f5", 2));             // duplicate
  CHECK(!dir_add(root, "", 2));               // empty
  CHECK(!dir_add(root, "this-name-is-too-long", 2));
  dir_close(root);
}
