/********************************************************************************
 * Garbage collector
 * Copyright 1998-2002 Michael Golm
 * Copyright 2001-2002 Joerg Baumann
 *******************************************************************************/

#ifndef GC_IMP_H
#define GC_IMP_H

#ifdef ENABLE_GC
#include "gc_move.h"

void freezeThreads(DomainDesc * domain);

void walkStacks(DomainDesc * domain, HandleReference_t handler);
void walkUsedPortals(DomainDesc * domain, HandleReference_t handler);
int sweepPortals(DomainDesc * domain, HandleReference_t handler);
void walkStatics(DomainDesc * domain, HandleReference_t handler);
void walkPortals(DomainDesc * domain, HandleReference_t handler);
void walkRegistered(DomainDesc * domain, HandleReference_t handler);
void walkSpecial(DomainDesc * domain, HandleReference_t handler);
void walkInterrupHandlers(DomainDesc * domain, HandleReference_t handler);

void walkRootSet(DomainDesc * domain,
		 HandleReference_t stacksHandler,
		 HandleReference_t staticsHandler,
		 HandleReference_t portalsHandler,
		 HandleReference_t registeredHandler,
		 HandleReference_t specialHandler,
		 HandleReference_t interruptHandlersHandler);

/************************************************/
//FIXME
#define FORWARD_MASK            0x00000001
#define FORWARD_PTR_MASK        0xfffffffe

/* flag word is used as forwarding pointer
   flags must be at high position 
*/

#define GC_FORWARD 0x00000001
#define GC_WHITE   0x00000000


#define DEBUG_ALL   1
#define DEBUG_NO    0

#ifdef DBG_GC
#define GC_DEBUG_LEVEL DEBUG_ALL
#else
#define GC_DEBUG_LEVEL DEBUG_NO
#endif


#if(GC_DEBUG_LEVEL == DEBUG_NO)
#define gc_dprintf(args...) while(0){printf(args);}
#else
#ifdef SMP
#define gc_dprintf(args...)   do{printf("CPU%d: ",get_processor_id()); printf(args);}while (0);
#else
#define gc_dprintf(args...)   printf(args)
#endif
#endif



#ifdef DBG_GC
# define IF_DBG_GC(n) n;
//# define IF_DBG_GC(n) do{n}while(0);
#else
# define IF_DBG_GC(n) while(0){n;}
#endif

#define FORBITMAP(map, mapsize, isset, notset) \
{ \
  u1_t * addr = map; \
  u4_t index; \
  u1_t bits = 0; \
  for(index = 0;index < mapsize; index++) { \
    if (index % 8 == 0) bits = *addr++; \
    if (bits&1) { \
      isset; \
    } else { \
      notset; \
    } \
    bits >>= 1; \
  } \
}

#endif				/* ENABLE_GC */

/* Correct a pointer to a TCB. The pointer may also point to a thread of another domain
 * or may have been corrected already: both are outside the heap that is collected and
 * must not be touched. */
#define MOVETCB(x) if ((x) && domain->gc.isInHeap(domain, (ObjectDesc *) thread2CPUState(x))) {tpr = (ThreadDescProxy *) thread2CPUState(x); handler(domain, (ObjectDesc **) & (tpr)); (x) = cpuState2thread((ObjectDesc *) tpr);}

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
ObjectDesc *gc_impl_shallowCopyCpuState(u4_t * dst, ThreadDescProxy * srcObj);
DomainProxy *gc_impl_shallowCopyDomain(u4_t * dst, DomainProxy * srcObj);
#endif

#endif				/* GC_IMP_H */
