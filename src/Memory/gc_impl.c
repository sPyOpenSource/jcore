/********************************************************************************
 * Garbage collector
 * Copyright 1998-2002 Michael Golm
 * Copyright 2001-2002 Joerg Baumann
 *******************************************************************************/

#ifdef ENABLE_GC
#include "all.h"

//FIXME
//#include "gc_memcpy.h"
#include "gc_move.h"
#include "gc_pa.h"
#include "gc_pgc.h"
#include "gc_common.h"
#include "gc_thread.h"
#include "gc_stack.h"
#include "gc_impl.h"

/*
 * freeze the threads in domain at known checkpoints, so we know the stackmaps 
 */
void freezeThreads(DomainDesc * domain)
{
	ThreadDesc *thread;

	IF_DBG_GC(printf("checking thread Positions ...\n"));
	for (thread = domain->threads; thread != NULL; thread = thread->nextInDomain) {
		if (thread == domain->gc.gcThread)
			continue;	/* don't scan my own stack */
		if (thread->isInterruptHandlerThread)
			continue;	/* don't scan interrupt stacks, they can not be interrupted by a GC and so they are not active */
		if (thread->state == STATE_AVAILABLE)
			continue;	/* don't scan stack of available threads */
		check_thread_position(domain, thread);
	}
}

#ifdef JAVASCHEDULER
struct schedwalk_s {
	DomainDesc *domain;	/* the domain that is collected */
	HandleReference_t handler;
};

/*
 * visit the schedulers of scheduledDomain if their objects are in the domain that is collected
 */
static void walkSchedulerObjects(DomainDesc * scheduledDomain, void *arg)
{
	struct schedwalk_s *walk = arg;
	DomainDesc *domain = walk->domain;
	HandleReference_t handler = walk->handler;
	ThreadDescProxy *tpr;
	HLSchedDesc *HLS;
	u4_t i;

	/* only real domains: a slot with an unknown state is not one */
	if (scheduledDomain->state < DOMAIN_STATE_CREATING || scheduledDomain->state > DOMAIN_STATE_ZOMBIE)
		return;

	for (i = 0; i < MAX_NR_CPUS; i++) {
		HLS = scheduledDomain->Scheduler[i];
		/* the scheduler of DomainZero has no threads and no object */
		if (HLS == NULL || HLS->SchedThread == NULL || HLS->SchedThread->domain != domain)
			continue;
		gc_dprintf("move HLScheduler %d\n", i);
		handler(domain, &(HLS->SchedObj));
		/* the kernel calls the scheduler in these threads */
		MOVETCB(HLS->SchedThread);
		MOVETCB(HLS->SchedActivateThread);
	}
}
#endif

#ifdef SMP
/*
 * The collector moves the objects of the domain and does not stop the other CPUs.
 * This is safe as long as the domain runs only on this CPU.
 */
static void checkSingleCPUDomain(DomainDesc * domain)
{
	extern ThreadDesc *__current[MAX_NR_CPUS];
	u4_t i, j;

	if (klock_active && domain != domainZero && domain->homeCpu != get_processor_id())
		sys_panic("GC: domain %d belongs to CPU%d", domain->id, domain->homeCpu);
	for (i = 0; i < MAX_NR_CPUS; i++) {
		if (i == get_processor_id())
			continue;
		if (__current[i] != NULL && __current[i]->domain == domain)
			sys_panic("GC: domain %d is running on CPU%d", domain->id, i);
#ifdef JAVASCHEDULER
		if (domain->Scheduler[i] != NULL && domain != domainZero)
			sys_panic("GC: domain %d is also scheduled on CPU%d", domain->id, i);
#endif
		for (j = 0; j < NUM_IRQs; j++) {
			if (ifirstlevel_object[i][j] != NULL && idomains[i][j] == domain)
				sys_panic("GC: domain %d handles IRQ %d on CPU%d", domain->id, j, i);
		}
	}
}
#endif

/* 
 * visit all static refernces in class cl 
 */
static void walkClass(DomainDesc * domain, Class * cl, HandleReference_t handler)
{
	ClassDesc *c = cl->classDesc;

#ifdef DBG_GCSTATIC
	if (c->staticFieldsSize) {
		printf("   scan class %s\n", cl->classDesc->name);
	}
	FORBITMAP(c->staticsMap, c->staticFieldsSize, {
		  /* reference slot */
		  printf("      %d found ref %p\n", index, cl->staticFields[index]);
		  handleReference(domain, (ObjectDesc **) & (cl->staticFields[index]));
		  }
		  , {
		  printf("      %d numeric\n", index);
		  }
	);
#else
	FORBITMAP(c->staticsMap, c->staticFieldsSize,	/* reference slot */
		  handler(domain, (ObjectDesc **) & (cl->staticFields[index])), {
		  });
#endif				/*DBG_GCSTATIC */
}

/* visit all references on the stacks for this domain*/
void walkStacks(DomainDesc * domain, HandleReference_t handler)
{
	ThreadDesc *thread;

	PGCB(STACK);
	IF_DBG_GC(printf("Scanning stacks...\n"));
	for (thread = domain->threads; thread != NULL; thread = thread->nextInDomain) {
		if (thread == domain->gc.gcThread)
			continue;	/* don't scan my own stack */
		if (thread->isInterruptHandlerThread)
			continue;	/* don't scan interrupt stacks, they can not be interrupted by a GC and so they are not active */
		if (thread->state == STATE_AVAILABLE)
			continue;	/* don't scan stack of available threads */
		walkStack(domain, thread, handler);
	}
	PGCE(STACK);
}

/*
 * visit all static references for this domain
 */
void walkStatics(DomainDesc * domain, HandleReference_t handler)
{
	u4_t i, k;
	LibDesc *lib;

	PGCB(STATIC);
	IF_DBG_GC(printf("Scanning classes...\n"));
	for (k = 0; k < domain->numberOfLibs; k++) {
		lib = domain->libs[k];
		for (i = 0; i < lib->numberOfClasses; i++) {
			walkClass(domain, &(lib->allClasses[i]), handler);
		}
	}
	PGCE(STATIC);
}

/* 
 * visit all portals for this domain 
 */
void walkPortals(DomainDesc * domain, HandleReference_t handler)
{
	u4_t i;
	DEPDesc *d;
	//printf("MOVE PORTALS\n");

	PGCB(SERVICE);
	IF_DBG_GC(printf("Scanning portals...\n"));
	/* TODO: perform GC on copy of service table and use locking only to reinstall table 
	 * all entries of original table must be marked as changing
	 */
	LOCK_SERVICETABLE;
	for (i = 0; i < MAX_SERVICES; i++) {
		d = domain->services[i];
		if (d == SERVICE_ENTRY_FREE || d == SERVICE_ENTRY_CHANGING)
			continue;
#ifndef SERVICE_EAGER_CLEANUP
		if (domain->services[i]->refcount == 1) {
			//printf("DELETE SERVICE %s\n", obj2ClassDesc(domain->services[i]->obj)->name);
			/* delete service (service object will stay on the heap as garbage) */
			domain->services[i]->refcount = 0;
			terminateThread(domain->services[i]->receiver);	/* thread is not in any queue (receiver is idle) */
			domain->services[i] = SERVICE_ENTRY_FREE;
			continue;
		}
#else
		ASSERT(domain->services[i]->refcount > 1);
#endif
		handler(domain, (ObjectDesc **) & (domain->services[i]));
	}
#ifdef NEW_PORTALCALL
	for (i = 0; i < MAX_SERVICES; i++) {
		if (domain->pools[i]) {
			//printf("MOVE POOL %d\n", i);
			handler(domain, (ObjectDesc **) & (domain->pools[i]));
		}
	}
#endif				/* NEW_PORTALCALL */
	UNLOCK_SERVICETABLE;
	PGCE(SERVICE);
}

/*
 * A service is unused when its own proxy holds the only reference (no other domain has a portal)
 * and its thread waits for a call. It is still needed if a Java object of the domain refers to
 * the proxy, see sweepPortals.
 */
static int isUnusedService(DEPDesc * d)
{
#ifdef NEW_PORTALCALL
	return 0;
#else
	return d->refcount == 1 && d->proxy != NULL && d->firstWaitingSender == NULL
	    && d->receiver != NULL && d->receiver->state == STATE_PORTAL_WAIT_FOR_SND;
#endif
}

/*
 * visit the services of this domain that are in use; sweepPortals must be called after the heap was scanned
 */
void walkUsedPortals(DomainDesc * domain, HandleReference_t handler)
{
	u4_t i;
	DEPDesc *d;

	LOCK_SERVICETABLE;
	for (i = 0; i < MAX_SERVICES; i++) {
		d = domain->services[i];
		if (d == SERVICE_ENTRY_FREE || d == SERVICE_ENTRY_CHANGING || isUnusedService(d))
			continue;
		handler(domain, (ObjectDesc **) & (domain->services[i]));
	}
	UNLOCK_SERVICETABLE;
}

/*
 * The heap was scanned: delete the unused services whose proxy was not reached.
 * Returns 1 if services were moved instead, because their proxy was reached. The caller
 * must then scan the new objects and call this function again.
 */
int sweepPortals(DomainDesc * domain, HandleReference_t handler)
{
	u4_t i;
	int moved = 0;
	DEPDesc *d;
	ThreadDesc *t;
	ThreadDescProxy *tpr;

#define FOREACH_UNMOVED_SERVICE \
	for (i = 0; i < MAX_SERVICES; i++) \
		if ((d = domain->services[i]) != SERVICE_ENTRY_FREE && d != SERVICE_ENTRY_CHANGING \
		    && domain->gc.isInHeap(domain, (ObjectDesc *) d))

	LOCK_SERVICETABLE;
	FOREACH_UNMOVED_SERVICE {
		if ((getObjFlags((ObjectDesc *) d) & FORWARD_MASK) == GC_FORWARD
		    || (getObjFlags((ObjectDesc *) d->proxy) & FORWARD_MASK) == GC_FORWARD) {
			handler(domain, (ObjectDesc **) & (domain->services[i]));
			moved = 1;
		}
	}
	if (!moved) {
		FOREACH_UNMOVED_SERVICE {
			/* the service object stays on the heap as long as Java objects refer to it */
			t = d->receiver;
			MOVETCB(t);
			d->refcount = 0;
			domain->services[i] = SERVICE_ENTRY_FREE;
			terminateThread(t);	/* idle, not in any queue */
		}
	}
	UNLOCK_SERVICETABLE;
	return moved;
}

/*
 * visit all registered objects (= in use by C core) for this domain 
 */
void walkRegistereds(DomainDesc * domain, HandleReference_t handler)
{
	u4_t i;

	PGCB(REGISTERED);
	IF_DBG_GC(printf("Scanning registered...\n"));
	for (i = 0; i < MAX_REGISTERED; i++) {
		if (domain->gc.registeredObjects[i] != NULL) {
			printf("register obj in domain %ld object %p\n", domain->id, &(domain->gc.registeredObjects[i]));
			handler(domain, &(domain->gc.registeredObjects[i]));
		}
	}

	PGCE(REGISTERED);
}

/*
 * visit all special objects in this domain for this domain 
 */
#ifdef TIMER_EMULATION
extern AtomicVariableProxy *atomic;
#endif
void walkSpecials(DomainDesc * domain, HandleReference_t handler)
{
	ThreadDesc *t;

	PGCB(SPECIAL)
	    IF_DBG_GC(printf("Scanning special...\n"));
	/*if (domain->gc.gcObject != NULL)
	   handler(domain, (ObjectDesc **) & (domain->gc.gcObject)); */
	if (domain->startClassName)
		handler(domain, (ObjectDesc **) & (domain->startClassName));
	if (domain->dcodeName != NULL)
		handler(domain, (ObjectDesc **) & (domain->dcodeName));
	if (domain->libNames != NULL)
		handler(domain, (ObjectDesc **) & (domain->libNames));
	if (domain->argv != NULL)
		handler(domain, (ObjectDesc **) & (domain->argv));
	if (domain->initialPortals != NULL)
		handler(domain, (ObjectDesc **) & (domain->initialPortals));
	if (domain->initialNamingProxy != NULL)
		handler(domain, (ObjectDesc **) & (domain->initialNamingProxy));
#ifdef TIMER_EMULATION
	if ((atomic != NULL)
	    && GC_FUNC_NAME(isInHeap) (domain, (ObjectDesc *) atomic))
		handler(domain, (ObjectDesc **) & atomic);
#endif
#ifdef JAVASCHEDULER
	{
		int i;
		ThreadDescProxy *tpr;
		/* move references to HLscheduler objects */
		/* FIXME: 1) domain-control-blocks of other domains are touched
		   2) very expensive (all domains are visited) */

		struct schedwalk_s walk;
		walk.domain = domain;
		walk.handler = handler;
		foreachDomain1(walkSchedulerObjects, &walk);

		/* move references to LLscheduler objects */
		for (i = 0; i < MAX_NR_CPUS; i++)
			if (CpuInfo[i] != NULL && CpuInfo[i]->LowLevel.SchedThread != NULL
			    && domain == CpuInfo[i]->LowLevel.SchedThread->domain) {
				if (CpuInfo[i]->LowLevel.SchedObj != NULL) {
					gc_dprintf("move LLScheduler %d\n", i);
					handler(domain, &(CpuInfo[i]->LowLevel.SchedObj));
				}
				MOVETCB(CpuInfo[i]->LowLevel.SchedThread);
			}

		/* threads of this domain that are scheduled by DomainZero */
		DomZero_gc_runq(domain, handler);
	}
#endif

	/*
	 *  object references in domain control block 
	 */
	if (domain->naming) {
		gc_dprintf("move naming\n");
		handler(domain, (ObjectDesc **) & (domain->naming));
	}
#ifdef PORTAL_INTERCEPTOR
	if (domain->outboundInterceptorObject) {
		gc_dprintf("move interceptor\n");
		handler(domain, (ObjectDesc **) & (domain->outboundInterceptorObject));
	}
	if (domain->inboundInterceptorObject) {
		gc_dprintf("move interceptor\n");
		handler(domain, (ObjectDesc **) & (domain->inboundInterceptorObject));
	}
#endif				/* PORTAL_INTERCEPTOR */

	/*
	 *  TCBs in domain control block 
	 * Copying the first TCB is sufficient as all other TCBs are reachable from this one
	 */
	{
		extern ThreadDesc *switchBackTo;
		ThreadDesc *tp;
		ThreadDescProxy *tpr;

		gc_dprintf("move first TCB\n");
		MOVETCB(domain->threads);
#ifndef NEW_SCHED
		gc_dprintf("move first runq TCB\n");
		MOVETCB(domain->firstThreadInRunQueue);
		gc_dprintf("move last runq TCB\n");
		MOVETCB(domain->lastThreadInRunQueue);
		gc_dprintf("move gc thread TCB\n");
#else
		Sched_gc_rootSet(domain, handler);
#endif

		MOVETCB(domain->gc.gcThread);
		if (switchBackTo && switchBackTo->domain == domain) {	/* switchback is domainzero thread when gc is fired off by domainmanager.gc() */
			gc_dprintf("move switchback TCB\n");
			MOVETCB(switchBackTo);	// thread that was interrupted by GC (oneshot) */
		}

		/* move current thread TCB */
		gc_dprintf("move current TCB\n");
		tpr = thread2CPUState(curthr());
		handler(domain, (ObjectDesc **) & (tpr));
		*(curthrP()) = cpuState2thread(tpr);


	}

	/* TCBs now are objects on the heap and are scanned for references the normal way */


#ifdef JAVA_MONITOR_COMMANDS
	gc_monitor_commands(domain);
#endif
	gc_dprintf("walkSpecials done\n");
	PGCE(SPECIAL);
}

/*
 * visit all references to interrupt handler objects in this domain
 */
void walkInterrupHandlers(DomainDesc * domain, HandleReference_t handler)
{
	u4_t i, j;

	/* Interrupt handler objects */
	PGCB(INTR);
	for (i = 0; i < MAX_NR_CPUS; i++) {	/* FIXME: must synchronize with these CPUs!! */
		for (j = 0; j < NUM_IRQs; j++) {
			if (ifirstlevel_object[i][j] != NULL && idomains[i][j] == domain) {
				gc_dprintf("move interrupt handler\n");
				handler(domain, &(ifirstlevel_object[i][j]));
			}
		}
	}
	PGCE(INTR);
}

/*
 * visit all non-heap references for this domain 
 */
void walkRootSet(DomainDesc * domain, HandleReference_t stackHandler, HandleReference_t staticHandler,
		 HandleReference_t portalHandler, HandleReference_t registeredHandler, HandleReference_t specialHandler,
		 HandleReference_t interruptHandlerHandler)
{
#ifdef SMP
	checkSingleCPUDomain(domain);
#endif
	if (stackHandler)
		walkStacks(domain, stackHandler);
	if (staticHandler)
		walkStatics(domain, staticHandler);
	if (portalHandler)
		walkPortals(domain, portalHandler);
	if (registeredHandler)
		walkRegistereds(domain, registeredHandler);
	if (specialHandler)
		walkSpecials(domain, specialHandler);
	if (interruptHandlerHandler)
		walkInterrupHandlers(domain, interruptHandlerHandler);
}

#endif				/* ENABLE_GC */

static void gc_memrefObjCB(DomainDesc * domain, ObjectDesc * obj, u4_t objsize, u4_t flags)
{
	ClassDesc *cl = *(ClassDesc **) (((ObjectDesc *) (obj))->vtable - 1);
	//printf("%s\n",cl->name);
	FORBITMAP(cl->map, cl->instanceSize, {
		  /* reference slot */
		  if (obj->data[index]
		      && getObjFlags((ObjectDesc *) (obj->data[index])) == OBJFLAGS_MEMORY) printf("   %s[%ld]=%p\n", cl->name,
												   index,
												   (void *) (obj->data[index]));},
		  {
		  ;});
	//printf("OK\n");
}
static void gc_memrefArrCB(DomainDesc * domain, ObjectDesc * object, u4_t objsize, u4_t flags)
{
	ArrayDesc *obj = (ArrayDesc *) object;
	int index;
	if (strcmp(obj->arrayClass->name, "[Ljx/zero/Memory;") == 0) {
		for (index = 0; index < obj->size; index++)
			if (obj->data[index] && getObjFlags((ObjectDesc *) (obj->data[index])) == OBJFLAGS_MEMORY)
				printf("   %s[%ld]=%p\n", obj->arrayClass->name, index, (void *) (obj->data[index]));

	}
}

u4_t *gc_memrefRootCB(DomainDesc * domain, ObjectDesc ** refPtr)
{
	u4_t *forward = NULL;
	ClassDesc *refcl;
	u4_t flags;
	ObjectDesc *ref = *refPtr;

	if (ref == NULL)
		return NULL;

	flags = getObjFlags(ref);
	flags &= FLAGS_MASK;
	if (flags == OBJFLAGS_MEMORY) {
		printf("ROOT %p\n", *refPtr);
	}
	return *refPtr;
}

void print_memref(jint domainID)
{
	DomainDesc *domain = findDomain(domainID);
#ifndef GC_USE_ONLY_ONE
	domain->gc.walkHeap(domain, gc_memrefObjCB, gc_memrefArrCB, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
#endif

	walkRootSet(domain, gc_memrefRootCB, gc_memrefRootCB, gc_memrefRootCB, gc_memrefRootCB, gc_memrefRootCB, gc_memrefRootCB);
}
