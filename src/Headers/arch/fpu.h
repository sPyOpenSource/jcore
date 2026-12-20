#ifndef FPU_H
#define FPU_H

/*
 * SSE and x87 registers of Java threads. Compiled code uses SSE for float
 * and double, and x87 for the remainder (%).
 *
 * Lazy switching:
 *  - When a CPU changes its current thread, the registers of the outgoing
 *    thread are saved if it used them in its time slice, and CR0.TS is set.
 *  - The next x87 or SSE instruction then traps (#NM, vector 7), and
 *    fpu_trap() loads the registers of the thread that is running now.
 *  - Threads that never use them cost nothing more than setting CR0.TS.
 * The registers are always saved when a thread stops running, so the
 * thread can continue on any CPU.
 *
 * fpu_live[cpu] is the FXSAVE area of the thread whose registers are in
 * that CPU now, or 0 if there is none (then CR0.TS is set).
 */

#define FPU_CPUS 16		/* at least MAX_NR_CPUS */
#define FPU_AREA_SIZE 512	/* bytes for FXSAVE */
#define CR0_TS 8		/* CR0 bit "task switched" */

#ifdef ASSEMBLER

/*
 * Use where the current thread of this CPU changes. OFF is a register that
 * holds cpu*4, TMP any other register. Keeps all registers; changes only
 * the arithmetic flags.
 */
#define FPU_SWITCH_OUT_OFF(OFF, TMP) \
	pushl	TMP ;\
	movl	fpu_live(OFF),TMP ;\
	testl	TMP,TMP ;\
	jz	7771f ;\
	fxsave	(TMP) ;\
	movl	$0,fpu_live(OFF) ;\
7771:	movl	%cr0,TMP ;\
	orl	$CR0_TS,TMP ;\
	movl	TMP,%cr0 ;\
	popl	TMP

/*
 * The same, where SLOT is a register that holds &__current[cpu]. Does
 * nothing if SLOT points somewhere else. SLOT must not be %eax.
 */
#define FPU_SWITCH_OUT_SLOT(SLOT) \
	pushl	%eax ;\
	movl	SLOT,%eax ;\
	subl	$__current,%eax ;\
	cmpl	$(4*FPU_CPUS),%eax ;\
	jae	7772f ;\
	FPU_SWITCH_OUT_OFF(%eax, SLOT) ;\
7772:	popl	%eax

#else

extern void *fpu_live[FPU_CPUS];
void fpu_cpu_init(void);
void fpu_trap(void);

#endif
#endif
