#ifndef MONITOR_H
#define MONITOR_H

#include "core/thread.h"
#include "arch/context.h"

void checkStackTrace(ThreadDesc * thread, u4_t * base);
void printStackTrace(char *prefix, ThreadDesc * thread, u4_t * base);
void printNStackTrace(char *prefix, ThreadDesc * thread, u4_t * base,
		      int n);
void print_panic_context(char *prefix, ThreadDesc * thread, DomainDesc * domain);
#ifdef KERNEL
void printTraceFromCtx(char *prefix, ThreadDesc * thread,
		       struct irqcontext *ctx);
void printTraceFromStoredCtx(char *prefix, ThreadDesc * thread,
			     unsigned long *ctx);
void monitor(struct irqcontext_timer *ctx);
#else
void printTraceFromCtx(char *prefix, ThreadDesc * thread,
		       struct sigcontext *ctx);
void printTraceFromStoredCtx(char *prefix, ThreadDesc * thread,
			     unsigned long *ctx);
void monitor(struct sigcontext *ctx);
#endif
void dump_data(ObjectDesc * o);
void dumpThreadInfo(ThreadDesc * t);

void printHeapUsage(DomainDesc * d);

void register_command(char *name, ObjectHandle cmd, DomainDesc * domain);

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
void console(int line, char *msg);
void dumpDomainInfo(DomainDesc * domain);
void dumpObject(ObjectDesc * o);
void printStackTraceNew(char *prefix);
void send_binary(char *name, char * data, u4_t size);
#endif

#endif				/* MONITOR_H */
