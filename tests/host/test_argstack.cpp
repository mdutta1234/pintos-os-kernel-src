// U2: argument stack builder (src/userprog/argstack.h).
#include <string.h>

#include <string>
#include <vector>

#include "testlib.hpp"
#include "userprog/argstack.h"

namespace {
constexpr uintptr_t kBase = 0xBFFFF000u;  // one page below PHYS_BASE
constexpr size_t kPage = 4096;

struct Built {
  bool ok;
  uint32_t esp;
  std::vector<uint8_t> mem;
};

Built build(const std::string& cmd, size_t size = kPage, uintptr_t base = 0xC0000000u - kPage) {
  Built b;
  b.mem.assign(size, 0xAA);  // poison: unwritten bytes stay visible
  std::string copy = cmd;
  b.esp = 0;
  b.ok = argstack_build(copy.data(), b.mem.data(), base, size, &b.esp);
  return b;
}

uint32_t word(const Built& b, uint32_t addr, uintptr_t base = 0xC0000000u - kPage) {
  uint32_t v;
  memcpy(&v, b.mem.data() + (addr - base), 4);
  return v;
}

std::string cstr(const Built& b, uint32_t addr, uintptr_t base = 0xC0000000u - kPage) {
  return std::string(reinterpret_cast<const char*>(b.mem.data() + (addr - base)));
}

// Checks the layout and returns the decoded argv.
std::vector<std::string> decode(const Built& b) {
  uint32_t esp = b.esp;
  CHECK_EQ(word(b, esp), 0u);                  // fake return address
  uint32_t argc = word(b, esp + 4);
  uint32_t argv = word(b, esp + 8);
  CHECK_EQ(argv, esp + 12);                    // argv points just above itself
  std::vector<std::string> out;
  for (uint32_t i = 0; i < argc; i++) out.push_back(cstr(b, word(b, argv + 4 * i)));
  CHECK_EQ(word(b, argv + 4 * argc), 0u);      // argv[argc] == NULL
  return out;
}
}  // namespace

TEST(one_argument) {
  Built b = build("echo");
  CHECK(b.ok);
  auto args = decode(b);
  CHECK_EQ(args.size(), 1u);
  CHECK(args[0] == "echo");
}

TEST(several_arguments) {
  Built b = build("args-many a b c d e f g h i j k l m n o p q r s t u v");
  CHECK(b.ok);
  auto args = decode(b);
  CHECK_EQ(args.size(), 23u);
  CHECK(args[0] == "args-many");
  CHECK(args[22] == "v");
}

TEST(extra_spaces_ignored) {
  Built b = build("   ls    -l     /  ");
  CHECK(b.ok);
  auto args = decode(b);
  CHECK_EQ(args.size(), 3u);
  CHECK(args[1] == "-l");
  CHECK(args[2] == "/");
}

TEST(empty_and_blank_command_rejected) {
  CHECK(!build("").ok);
  CHECK(!build("     ").ok);
}

TEST(alignment_for_every_length) {
  std::string cmd = "p";
  for (int len = 0; len < 40; len++, cmd += "xy") {
    Built b = build(cmd + " arg1 arg2");
    CHECK(b.ok);
    CHECK_EQ((b.esp + 4) % 16, 0u);
    CHECK_EQ(b.esp % 4, 0u);
  }
}

TEST(strings_stay_inside_the_page) {
  Built b = build("prog one two");
  CHECK(b.ok);
  uint32_t argv = word(b, b.esp + 8);
  for (int i = 0; i < 3; i++) {
    uint32_t p = word(b, argv + 4 * i);
    CHECK(p >= 0xC0000000u - kPage && p < 0xC0000000u);
  }
  CHECK(b.esp >= 0xC0000000u - kPage);
}

TEST(too_many_arguments_rejected) {
  std::string cmd = "p";
  for (int i = 0; i < ARGSTACK_MAX_ARGS; i++) cmd += " a";  // 129 words
  CHECK(!build(cmd).ok);
  std::string ok_cmd = "p";
  for (int i = 0; i < ARGSTACK_MAX_ARGS - 1; i++) ok_cmd += " a";  // exactly 128
  CHECK(build(ok_cmd).ok);
}

TEST(overflow_of_one_page_rejected) {
  CHECK(!build("p " + std::string(5000, 'x')).ok);
  // Fill so strings fit but the pointer table does not: find the boundary.
  bool saw_fail = false, saw_ok = false;
  for (size_t len = 3900; len < 4096; len++) {
    Built b = build("p " + std::string(len, 'x'));
    if (b.ok) saw_ok = true; else saw_fail = true;
    if (b.ok) CHECK(b.esp >= 0xC0000000u - kPage);
  }
  CHECK(saw_ok);
  CHECK(saw_fail);
}

TEST(small_region_rejected_cleanly) {
  CHECK(!build("prog a b c", 16).ok);
  CHECK(!build("prog", 8).ok);
}

TEST(nothing_written_below_esp) {
  Built b = build("prog a b");
  CHECK(b.ok);
  for (size_t i = 0; i < b.esp - (0xC0000000u - kPage); i++) CHECK_EQ(b.mem[i], 0xAA);
}
