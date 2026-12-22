#ifdef SMP
	
#include "arch/irq.h"
#include "arch/intr.h"
#include "arch/klock.h"
	
	.text


.global call_function_ipi
	
 
	/*
	*
	* Inter Processor Interrupt
	*
	*/	
	.align 4
	.type	 ipiint,@function
//	.globl ipiint
ipiint:
	/* SAVE	is done */

	popl %ecx /* ecx now contains the interrupt handler addr. */

	call  *%ecx		
	call ack_APIC_irq

	popl   %ebx /* ebx now contains the interrupt number */

#ifdef IRQ_STATISTICS	
	call get_processor_id
	
	/* ebx must contain irq */
	/* eax must contain cpu id*/
	/* iprocessed[eax][ebx]++; */
	leal 0(,%ebx,4),%ebx		/* irq *4 */
	sall $10,%eax			/* cpuID *256 *4 */
	incl iprocessed(%eax,%ebx)
#endif	 

	/* return from interrupt */
	RESTORE
	KLOCK_IRET
	
.Lipiint_end:		
	.size ipiint, .Lipiint_end-ipiint

	
	.align 4
call_function_ipi:
     	SAVE	/* = push eax,ecx,edx,ebx,esp,ebp,esi,edi-es,fs,gs */
	KLOCK_ACQUIRE
    	pushl	$CALL_FUNCTION_IRQNR	
	pushl	$call_function_ipi_handler	
	jmp	ipiint

	/* Ends the hlt of a CPU in cpu_sleep, which then looks for a runnable thread.
	   Needs no lock. */
	.align 4
.global wake_ipi
wake_ipi:
	pushl	%eax
	movl	lapic_addr,%eax
	movl	$0,0xB0(%eax)	/* APIC_EOI */
	popl	%eax
	iret

	/* The kernel lock, see arch/klock.h. Interrupts are disabled. Both keep all
	   registers except the flags. */
	.align 16
.global klock_acquire
klock_acquire:
	cmpl	$0,klock_active
	je	3f
	pushl	%eax
	pushl	%ecx
	call	get_processor_id
	leal	1(%eax),%ecx
	cmpl	%ecx,klock_owner
	je	2f			/* nested */
	/* First come, first served: a CPU that takes the lock again and again, for example
	   in a loop with yield, must not keep the others out. */
	movl	$1,%eax
	lock
	xaddl	%eax,klock_next
1:	cmpl	%eax,klock_serving
	jne	4f
	movl	%ecx,klock_owner
2:	popl	%ecx
	popl	%eax
3:	ret
4:	pause
	cmpl	$0,klock_panic
	je	1b
	/* Another CPU panics: stop this one. The panicking CPU itself owns the lock. */
	cmpl	%ecx,klock_panic
	je	2b
5:	cli
	hlt
	jmp	5b

	.align 16
.global klock_release
klock_release:
	cmpl	$0,klock_active
	je	3f
	pushl	%eax
	call	get_processor_id
	incl	%eax
	cmpl	%eax,klock_owner
	jne	2f			/* the interrupts were enabled already */
	cmpl	$0,klock_panic
	jne	2f
	movl	$0,klock_owner
	incl	klock_serving		/* only the owner writes it */
2:	popl	%eax
3:	ret

#endif
