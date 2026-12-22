#ifdef KERNEL
#ifdef SMP

#include "config.h"
#include "arch/smp_detect.h"
#include "arch/lapic.h"
#include "arch/minic.h"
#include "misc.h"
#include "arch/irq.h"
#include "core/spinlock.h"
#include "arch/smp.h"
#include "arch/lowlevel.h"
#include "arch/klock.h"
#include "arch/io_apic.h"

/*
 * Each domain runs on one CPU only, its home. This is the home for the next domain: the boot
 * CPU for the first one, which has the drivers, and the other CPUs in turn for the rest.
 */
int smp_choose_home_cpu(void)
{
	static int last = 0;
	static int first = 1;
	int i;

	/* interrupts must reach the CPU of their handler, so the IO-APIC has to route them */
	if (!klock_active)	/* one CPU, or this is DomainZero */
		return klock_boot_cpu();
	if (first || !io_apic_routes_irqs()) {
		first = 0;
		return klock_boot_cpu();
	}
	for (i = 0; i < num_processors_online; i++) {
		last = (last + 1) % num_processors_online;
		if (online_cpu_ID[last] != BSP_id)
			break;
	}
	return online_cpu_ID[last];
}

/* The kernel lock, see arch/klock.h */

volatile unsigned int klock_active = 0;
volatile unsigned int klock_owner = 0;
volatile unsigned int klock_next = 0;	/* ticket for the next CPU that wants the lock */
volatile unsigned int klock_serving = 0;	/* ticket of the owner */
volatile unsigned int klock_panic = 0;	/* CPU ID + 1 of the CPU that panics */
#define CPU_POLLS  1
#define CPU_HALTED 2
static volatile char cpu_sleeping[MAX_NR_CPUS];

/* Called by the boot CPU with disabled interrupts, when the others wait in start_secondary. */
void klock_start(void)
{
	if (num_processors_online < 2)
		return;
	klock_next = 1;	/* ticket 0 is mine */
	klock_owner = get_processor_id() + 1;
	klock_active = 1;
}

int klock_boot_cpu(void)
{
	return smp_found ? BSP_id : 0;
}

void klock_leaked(unsigned int flags)
{
	if ((flags & 0x200) != 0 && klock_owner == get_processor_id() + 1 && klock_panic == 0)
		sys_panic("kernel lock held with interrupts enabled");
}

void klock_force(void)
{
	unsigned int me = get_processor_id() + 1;
	int i;

	asm volatile ("cli");
	if (!klock_active)
		return;
	if (!cas((u4_t *) & klock_panic, 0, me) && klock_panic != me)
		for (;;)	/* one report is enough */
			asm volatile ("cli; hlt");
	/* give the owner a chance to finish */
	for (i = 0; i < 100000000 && klock_owner != 0 && klock_owner != me; i++)
		asm volatile ("pause");
	klock_owner = me;
}

#define CPU_POLL_CYCLES 200000

/*
 * A CPU that has just called a portal of a domain on another CPU gets the answer soon. To stop
 * the CPU and to wake it with an IPI takes much longer than most calls, above all in a virtual
 * machine. So look for work for about 0.1 ms before hlt.
 */
void cpu_sleep(void)
{
	int cpu = get_processor_id();

	if (klock_active) {
		unsigned long long start, now;

		cpu_sleeping[cpu] = CPU_POLLS;
		asm volatile ("call klock_release; sti":::"memory", "cc");
		asm volatile ("rdtsc":"=A" (start));
		do {
			asm volatile ("pause");
			asm volatile ("rdtsc":"=A" (now));
		} while (cpu_sleeping[cpu] != 0 && now - start < CPU_POLL_CYCLES);
		asm volatile ("cli; call klock_acquire":::"memory", "cc");
		if (cpu_sleeping[cpu] == 0)
			return;	/* cpu_wake was called */
	}
	cpu_sleeping[cpu] = CPU_HALTED;
	/* An IPI sent after the release stays pending until hlt, because sti takes effect after it. */
	asm volatile ("call klock_release; sti; hlt; cli; call klock_acquire":::"memory", "cc");
	cpu_sleeping[cpu] = 0;
}

void cpu_wake(int cpu)
{
	int state = cpu_sleeping[cpu];

	cpu_sleeping[cpu] = 0;
	if (state == CPU_HALTED && cpu != get_processor_id())
		send_IPI(cpu, WAKE_VECTOR);
}

// Structure and data for smp_call_function().
static volatile struct call_data_struct {
	int (*func) (void *info);
	void *info;
	volatile int started;
	volatile int finished;
	int wait;
	int result;
} *call_data = NULL;

#if 0
int smp_call_function(int dest, int (*func) (void *info), void *info, int wait, int *result)
{
	while (_smp_call_function(dest, func, info, wait, result) == 1);
}

// this function sends a 'generic call function' IPI to all other CPUs in the system.
int _smp_call_function(int dest, int (*func) (void *info), void *info, int wait, int *result)
/*
 * [SUMMARY] Run a function on other CPU(s).
 * <dest> The destination CPU ID (or APIC_DEST_SELF, ..._ALLINC or ..._ALLBUT  )
 * <func> The function to run. This must be fast and non-blocking.
 * <info> An arbitrary pointer to pass to the function.
 * <wait> If true, wait (atomically) until function has completed on other CPU(s).
 * <result> (if wait == true) pointer to an int for the result of the function (may be NULL)
 * [RETURNS] 1 if another CPU has the "lock";  0 on success
 * on success: Does not return until remote CPUs are nearly 
 * ready to execute <<func>>.
 *
 * You should not call this function with disabled interrupts or from a
 * hardware interrupt handler.
 * But if you do, check the result and do NOT loop until success
 */
{
	struct call_data_struct data;
	int cpus;

	bprintf("CPU%d: smp_call_function called\n", get_processor_id());

	if (dest == APIC_DEST_ALLINC)
		cpus = num_processors_online;
	else if (dest == APIC_DEST_ALLBUT)
		cpus = num_processors_online - 1;
	else			/*if (dest < 0x10 || dest == APIC_DEST_SELF) */
		cpus = 1;

	if (cpus == 0)
		return 0;

	data.func = func;
	data.info = info;
	data.started = 0;
	data.finished = 0;
	data.wait = wait;
	data.result = 0;

	/* set call_data to &data: (with CAS)
	   if (call_data == NULL); call_data = &data; */
	if (!cas(&call_data, NULL, &data))
		return 1;

	/* Send a message to all other CPUs and wait for them to respond */
	send_IPI(dest, CALL_FUNCTION_VECTOR);

	/* Wait for response */
	while (data.started != cpus);	//todo: timeout

	if (wait) {
		while (data.finished != cpus);
		if (result != NULL)
			*result = data.result;
	}
	return 0;
}

void call_function_ipi_handler(void)
{
	struct call_data_struct data, *dataPtr;

	ASSERT(call_data != NULL);

	dataPrt = call_data;
	data = *call_data;

	call_data = NULL;	//ttt: error works only with one other CPU

	ack_APIC_irq();

	/* Notify initiating CPU that I've grabbed the data and am about to execute the function */
	atomic_inc(&dataPtr->started);

	/* At this point dataPtr may be invalid unless wait==1 */
	data.result = (*data.func) (data.info);

	if (data->wait) {	/* dataPtr is still valid */
		dataPtr->result = data.result;
		atomic_inc(&dataPtr->finished);
	}
}
#else				/* test */
// this function sends a 'generic call function' IPI to all other CPUs in the system.
int smp_call_function(int dest, int (*func) (void *info), void *info, int wait, int *result)
/*
 * [SUMMARY] Run a function on other CPU(s).
 * <dest> The destination CPU ID (or APIC_DEST_SELF, ..._ALLINC or ..._ALLBUT  )
 * <func> The function to run. This must be fast and non-blocking.
 * <info> An arbitrary pointer to pass to the function.
 * <wait> If true, wait  until function has completed on other CPU(s).
 * <result> (if wait == true) pointer to an int for the result of the function (may be NULL)
 * [RETURNS] 0 on success(always), else a negative status code. Does not return until
 * remote CPUs are nearly ready to execute <<func>> or are or have executed.
 *
 * You must not call this function with disabled interrupts or from a
 * hardware interrupt handler.
 */
{
	struct call_data_struct data;
	int cpus;
	static spinlock_t lock = SPIN_LOCK_UNLOCKED;
	bprintf("CPU%d: smp_call_function called\n", get_processor_id());

	if (dest == APIC_DEST_ALLINC)
		cpus = num_processors_online;
	else if (dest == APIC_DEST_ALLBUT)
		cpus = num_processors_online - 1;
	else			/*if (dest < 0x10 || dest == APIC_DEST_SELF) */
		cpus = 1;
	if (cpus == 0)
		return 0;

	data.func = func;
	data.info = info;
	data.started = 0;
	data.finished = 0;
	data.wait = wait;
	data.result = 0;

	spin_lock(&lock);
	call_data = &data;
	/* Send a message to all other CPUs and wait for them to respond */
	send_IPI(dest, CALL_FUNCTION_VECTOR);

	/* Wait for response */
	while (data.started != cpus);	//todo: timeout

	if (wait) {
		while (data.finished != cpus);
		if (result != NULL)
			*result = data.result;
	}
	spin_unlock(&lock);
	return 0;
}

void call_function_ipi_handler(void)
{
	int (*func) (void *info) = call_data->func;
	void *info = call_data->info;
	int wait = call_data->wait;
	int result;

	unsigned int clock = read_APIC_ticks();	// save scheduler clock
	set_APIC_ticks(0);	// stop scheduler

	ack_APIC_irq();

	// Notify initiating CPU that I've grabbed the data and am about to execute the function
	atomic_inc(&call_data->started);

	// At this point the info structure may be out of scope unless wait==1
	result = (*func) (info);
	if (wait) {
		call_data->result = result;
		atomic_inc(&call_data->finished);
	}
	if (read_APIC_ticks() == 0)	// not changed??
		set_APIC_ticks(clock);	// restart scheduler
}
#endif				/* test */

#endif
#endif
