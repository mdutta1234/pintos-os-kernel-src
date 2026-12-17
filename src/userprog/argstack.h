#ifndef USERPROG_ARGSTACK_H
#define USERPROG_ARGSTACK_H

/* Builds the initial user stack for a new process.

   Header-only and free of kernel dependencies so that the same code
   runs inside Pintos and in the host unit tests (tests/host). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ARGSTACK_MAX_ARGS 128

/** Splits CMDLINE (modified in place) into words and lays out, at the top
   of the writable region MEM, the strings, argv[], argv, argc and a fake
   return address.

   MEM is SIZE bytes that the user program sees at addresses BASE up to
   BASE + SIZE.  Stores the new user stack pointer in *ESP_OUT, chosen so
   that (esp + 4) is 16-byte aligned.  Returns false, leaving MEM in an
   unspecified state, if there are no words, too many words, or the
   result does not fit. */
static inline bool
argstack_build (char *cmdline, uint8_t *mem, uintptr_t base, size_t size,
                uint32_t *esp_out)
{
  char *argv[ARGSTACK_MAX_ARGS];
  uint32_t addr[ARGSTACK_MAX_ARGS];
  uintptr_t sp = base + size;
  char *tok, *save;
  int argc = 0, i;
  size_t pad, words;
  uint32_t v;

  for (tok = strtok_r (cmdline, " ", &save); tok != NULL;
       tok = strtok_r (NULL, " ", &save))
    {
      if (argc >= ARGSTACK_MAX_ARGS)
        return false;
      argv[argc++] = tok;
    }
  if (argc == 0)
    return false;

  for (i = argc - 1; i >= 0; i--)
    {
      size_t len = strlen (argv[i]) + 1;
      if (sp - base < len)
        return false;
      sp -= len;
      memcpy (mem + (sp - base), argv[i], len);
      addr[i] = (uint32_t) sp;
    }

  sp &= ~(uintptr_t) 3;

  /* Words still to push: sentinel, argv[0..argc-1], argv, argc, return. */
  words = (size_t) argc + 4;
  pad = ((sp - 4 * words) + 4) & 15;
  if (sp - base < pad + 4 * words)
    return false;
  sp -= pad;
  memset (mem + (sp - base), 0, pad);

#define ARGSTACK_PUSH(VALUE)                    \
  do {                                          \
    v = (uint32_t) (VALUE);                     \
    sp -= 4;                                    \
    memcpy (mem + (sp - base), &v, 4);          \
  } while (0)

  ARGSTACK_PUSH (0);                            /* argv[argc] sentinel. */
  for (i = argc - 1; i >= 0; i--)
    ARGSTACK_PUSH (addr[i]);
  ARGSTACK_PUSH (sp);                           /* argv. */
  ARGSTACK_PUSH (argc);
  ARGSTACK_PUSH (0);                            /* Fake return address. */
#undef ARGSTACK_PUSH

  *esp_out = (uint32_t) sp;
  return true;
}

#endif /* userprog/argstack.h */
