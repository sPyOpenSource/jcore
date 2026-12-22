#ifndef KLOCK_H
#define KLOCK_H

/*
 * The kernel lock. The kernel protects its data by disabling the interrupts. That
 * excludes everything else only on one CPU, so with several CPUs a CPU that has its
 * interrupts disabled also owns this lock:
 *
 *      interrupts disabled  <=>  this CPU owns the kernel lock
 *
 * - Take it after each cli and at each interrupt or exception entry. A CPU that owns
 *   it already keeps it (nested sections).
 * - Release it just before the interrupts are enabled: sti, and popf or iret with a
 *   flags image that has IF set.
 * Whoever switches threads keeps the lock until the new thread enables the interrupts:
 * the old thread is then saved completely and its stack is no longer in use.
 *
 * It does nothing until smp_init calls klock_start, and with one CPU never.
 */

#ifdef SMP

#ifdef ASSEMBLER

/* All of these keep the general registers. */

#define KLOCK_ACQUIRE	call klock_acquire
#define KLOCK_RELEASE	call klock_release

/* popf */
#define KLOCK_POPF \
	testl	$0x200,(%esp) ;\
	jz	7773f ;\
	call	klock_release ;\
7773:	popf

/* iret: eip, cs and eflags are on the stack */
#define KLOCK_IRET \
	testl	$0x200,8(%esp) ;\
	jz	7774f ;\
	call	klock_release ;\
7774:	iret

#else

extern volatile unsigned int klock_active;	/* are several CPUs running? */
extern volatile unsigned int klock_owner;	/* CPU ID + 1, or 0 */

#define KLOCK_CLI	asm volatile("cli; call klock_acquire":::"memory","cc")
#define KLOCK_STI	asm volatile("call klock_release; sti":::"memory","cc")
#define KLOCK_SETEFLAGS(eflags) \
	asm volatile("pushl %0; testl $0x200,(%%esp); jz 1f; call klock_release; 1: popfl"::"r" (eflags):"memory","cc")

/* With interrupts enabled this CPU must not own the lock: finds a forgotten release. */
#ifdef DEBUG
void klock_leaked(unsigned int flags);
#define KLOCK_CHECK_ENTER(flags) if (klock_active) klock_leaked(flags)
#else
#define KLOCK_CHECK_ENTER(flags)
#endif

void klock_start(void);
void klock_force(void);		/* for a panic: get the lock in any case, and stop the other CPUs */
int klock_boot_cpu(void);
void cpu_sleep(void);		/* interrupts are disabled: enable them, wait for one, disable them */
void cpu_wake(int cpu);		/* a thread of this CPU became runnable; needs the lock */

#endif

#else				/* SMP */

#ifdef ASSEMBLER
#define KLOCK_ACQUIRE
#define KLOCK_RELEASE
#define KLOCK_POPF	popf
#define KLOCK_IRET	iret
#else
#define klock_active	0
#define KLOCK_CLI	asm volatile("cli")
#define KLOCK_STI	asm volatile("sti")
#define KLOCK_SETEFLAGS(eflags) asm volatile("pushl %0 ; popfl" : : "r" (eflags))
#define cpu_sleep()	asm volatile("sti; hlt; cli")
#define cpu_wake(cpu)
#define KLOCK_CHECK_ENTER(flags)
#define klock_force()	asm volatile("cli")
#define klock_boot_cpu() 0
#endif

#endif				/* SMP */
#endif				/* KLOCK_H */
