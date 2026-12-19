#ifndef ZERO_PROFILE_H
#define ZERO_PROFILE_H
#if defined PROFILE_SAMPLE || defined PREEMPTION_SAMPLE || defined SAMPLING_TIMER_IRQ
extern int do_sampling;
#endif
#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
void init_profiler_portal(void);
#endif

#endif
