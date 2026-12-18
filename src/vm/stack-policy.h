#ifndef VM_STACK_POLICY_H
#define VM_STACK_POLICY_H

/* When does a fault just below the stack mean "grow the stack"?

   Pure arithmetic, unit-tested on the host.  An access at ADDR counts as
   stack growth if it lies inside the stack region (at most MAX_STACK bytes
   below PHYS_BASE) and is no more than 32 bytes below the stack pointer ESP
   (PUSHA touches 32 bytes below ESP before ESP moves). */

#include <stdbool.h>
#include <stdint.h>

#define VM_STACK_SLACK 32u

static inline bool
vm_stack_access_ok (uintptr_t addr, uintptr_t esp, uintptr_t phys_base,
                    uintptr_t max_stack)
{
  if (addr >= phys_base)
    return false;
  if (addr < phys_base - max_stack)
    return false;
  return addr + VM_STACK_SLACK >= esp;
}

#endif /* vm/stack-policy.h */
