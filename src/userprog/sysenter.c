#include "userprog/sysenter.h"
#include <stdint.h>
#include "threads/loader.h"

#define MSR_SYSENTER_CS  0x174
#define MSR_SYSENTER_ESP 0x175
#define MSR_SYSENTER_EIP 0x176

extern void sysenter_entry (void);

static bool enabled;

static inline void
wrmsr (uint32_t msr, uint32_t value)
{
  asm volatile ("wrmsr" : : "c" (msr), "a" (value), "d" (0) : "memory");
}

/** Enables SYSENTER/SYSEXIT if the CPU supports them (CPUID.1:EDX bit 11). */
void
sysenter_init (void)
{
  uint32_t eax = 1, ebx, ecx, edx;

  asm volatile ("cpuid"
                : "+a" (eax), "=b" (ebx), "=c" (ecx), "=d" (edx));
  if (!(edx & (1u << 11)))
    return;

  wrmsr (MSR_SYSENTER_CS, SEL_KCSEG);
  wrmsr (MSR_SYSENTER_EIP, (uint32_t) sysenter_entry);
  enabled = true;
}

/** Points the fast system call stack at ESP0 (the running thread's
   kernel stack top).  Called whenever the running process changes. */
void
sysenter_set_stack (void *esp0)
{
  if (enabled)
    wrmsr (MSR_SYSENTER_ESP, (uint32_t) esp0);
}

bool
sysenter_enabled (void)
{
  return enabled;
}
