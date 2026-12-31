# Host unit tests.  Usage:  make test | make tsan | make bench | make clean
SRC     := ../../src
CXX     ?= g++
CXXFLAGS := -std=c++20 -O1 -g -Wall -Wextra -Werror -I. -I$(SRC)
TESTS   := fixed_point argstack stats slab spsc simd vm
FS_TEST := inode

BUILD   := build
ASAN    := -fsanitize=address,undefined -fno-sanitize-recover=undefined
TSAN    := -fsanitize=thread

.PHONY: test tsan bench pytest clean
test: $(TESTS:%=$(BUILD)/asan_%) $(BUILD)/asan_fs_inode $(BUILD)/asan_kglue
	@set -e; for t in $(TESTS); do echo "== $$t (ASan+UBSan)"; $(BUILD)/asan_$$t; done
	@echo "== fs_inode (ASan+UBSan, real inode.c + cache.c)"; $(BUILD)/asan_fs_inode
	@echo "== kglue (ASan+UBSan, real kglue.cpp)"; $(BUILD)/asan_kglue

tsan: $(BUILD)/tsan_spsc $(BUILD)/tsan_slab
	@set -e; for t in spsc slab; do echo "== $$t (TSan)"; $(BUILD)/tsan_$$t; done

$(BUILD)/asan_%: test_%.cpp testlib.hpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(ASAN) $< -o $@

$(BUILD)/asan_kglue: test_kglue.cpp $(SRC)/threads/kglue.cpp $(SRC)/threads/kbench.cpp $(SRC)/threads/kglue.h testlib.hpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(ASAN) test_kglue.cpp $(SRC)/threads/kglue.cpp $(SRC)/threads/kbench.cpp -o $@

$(BUILD)/tsan_%: test_%.cpp testlib.hpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(TSAN) $< -o $@

bench: $(BUILD)/bench_host
	$(BUILD)/bench_host

$(BUILD)/bench_host: bench_host.cpp | $(BUILD)
	$(CXX) -std=c++20 -O2 -I$(SRC) $< -o $@ -pthread

pytest:
	python3 -m unittest discover -s ../../scripts -p 'test_*.py' -v

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)

# F1: the real file-system C sources, compiled for the host against shims.
FS_C    := fsshim.c $(SRC)/filesys/inode.c $(SRC)/filesys/cache.c $(SRC)/filesys/directory.c $(SRC)/lib/kernel/list.c
FS_OBJ  := $(FS_C:%.c=$(BUILD)/fs_%.o)
FS_CFLAGS := -std=gnu11 -g -O1 -Wall -Wextra -Wno-unused-parameter $(ASAN) -Ishim -I$(SRC) -I.

$(BUILD)/fs_%.o: %.c fsshim.h | $(BUILD)
	@mkdir -p $(dir $@)
	gcc $(FS_CFLAGS) -c $< -o $@

$(BUILD)/fs_$(SRC)/%.o: $(SRC)/%.c | $(BUILD)
	@mkdir -p $(dir $@)
	gcc $(FS_CFLAGS) -c $< -o $@

$(BUILD)/asan_fs_inode: test_inode.cpp testlib.hpp fsshim.h $(FS_OBJ) | $(BUILD)
	$(CXX) -Ishim $(CXXFLAGS) $(ASAN) test_inode.cpp $(FS_OBJ) -o $@
