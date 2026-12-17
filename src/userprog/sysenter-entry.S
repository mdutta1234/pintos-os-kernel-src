#include "threads/loader.h"
#include "threads/flags.h"

/* Same values as SEL_UDSEG and SEL_UCSEG in userprog/gdt.h, which is
   not safe to include from assembly. */
#define SEL_UDSEG 0x23
#define SEL_UCSEG 0x1B

	.text

/* Fast system call entry, reached by the SYSENTER instruction.

   User convention (see examples/bench-syscall.c):
	%ecx = user stack pointer, which points at the system call
	       number followed by its arguments (same layout as int $0x30)
	%edx = user address to resume at

   On entry the CPU has loaded %cs/%ss with the kernel selectors and
   %esp with the thread's kernel stack top (MSR 0x175, kept current by
   tss_update).  Interrupts are off.  We build the same `struct
   intr_frame' that int $0x30 would, call the regular handler, then
   leave with SYSEXIT instead of IRET. */
.globl sysenter_entry
.func sysenter_entry
sysenter_entry:
	sti
	pushl $SEL_UDSEG		/* ss */
	pushl %ecx			/* esp */
	pushl $(FLAG_IF | FLAG_MBS)	/* eflags */
	pushl $SEL_UCSEG		/* cs */
	pushl %edx			/* eip */
	pushl %ebp			/* frame_pointer, as the intr stubs do */
	pushl $0			/* error_code */
	pushl $0x30			/* vec_no */
	pushl %ds
	pushl %es
	pushl %fs
	pushl %gs
	pushal

	cld
	mov $SEL_KDSEG, %eax
	mov %eax, %ds
	mov %eax, %es
	leal 56(%esp), %ebp

	pushl %esp
	call syscall_fast_handler
	addl $4, %esp

	popal
	popl %gs
	popl %fs
	popl %es
	popl %ds
	addl $12, %esp			/* vec_no, error_code, frame_pointer */
	popl %edx			/* eip */
	addl $8, %esp			/* cs, eflags */
	popl %ecx			/* esp */
	addl $4, %esp			/* ss */
	sysexit
.endfunc
