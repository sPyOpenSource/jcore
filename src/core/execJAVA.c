#include "config.h"
//#ifdef JAVASCHEDULER

#include "all.h"
#include "core/execJAVA.h"

/* see schedSWITCH.S */
void return_from_java0(ThreadDesc * next, ContextDesc * restore);
void return_from_java1(long param, ContextDesc * restore, ThreadDesc * next);
void return_from_java2(long param1, long param2, ThreadDesc * next, ContextDesc * restore);
#ifdef KERNEL
jint call_java(ContextDesc * backup, ThreadDesc * to);
#else
jint call_java(ThreadDesc * backup, ThreadDesc * to);
#endif
void destroy_call_java(ThreadDesc * to);

/*
 * Sanity-check a native-code pointer before we context-switch into it.
 * Valid ranges:
 *   - kernel .text   (linker.ld: __text_start .. __text_end)
 *   - domain code chunks allocated via malloc_nativecode() / jxmalloc(MEMTYPE_CODE)
 *     (checked across ALL domains, since the calling domain may differ from
 *      the domain that allocated the code chunk)
 */
/* The search state is passed to each domain through the argument, not kept
 * in static variables: another CPU can search at the same time. */
struct exec_addr_search {
	u4_t target;
	int found;
};

/* Kernel .text, from linker.ld */
extern char __text_start[], __text_end[];

static int is_kernel_text(u4_t a)
{
	return a >= (u4_t) __text_start && a < (u4_t) __text_end;
}

static void exec_addr_search_domain(DomainDesc *d, void *arg)
{
	struct exec_addr_search *search = arg;
	int i;
	if (search->found)
		return;
	for (i = 0; i <= d->cur_code && i < CODE_FRAGMENTS; i++) {
		if (d->code[i] != NULL &&
		    search->target >= (u4_t) d->code[i] &&
		    search->target < (u4_t) d->codeBorder[i]) {
			search->found = 1;
			return;
		}
	}
}

int is_executable_addr(void *addr)
{
	u4_t a = (u4_t)addr;
	struct exec_addr_search search;

	/* kernel text */
	if (is_kernel_text(a))
		return 1;

	/* registered code chunks of any domain */
	search.target = a;
	search.found = 0;
	foreachDomain1(exec_addr_search_domain, &search);
	return search.found;
}

/* Called from assembly (call.S, schedSWITCH.S) to validate a native-code
 * pointer before an indirect call or context switch. Returns 1 if valid, 0 if not. */
int validate_code_ptr(void *addr)
{
	u4_t a = (u4_t)addr;
	struct exec_addr_search search;
	int result;

	/* Kernel text is always valid, even during early boot before domains exist. */
	if (is_kernel_text(a))
		return 1;

	/* During early boot before domainZero exists, trust the pointer. */
	if (domainZero == NULL)
		return 1;

	/* After domains are up, also accept registered code chunks. */
	search.target = a;
	search.found = 0;
	foreachDomain1(exec_addr_search_domain, &search);
	result = search.found;

	if (!result) {
		printf("validate_code_ptr: REJECTED addr=0x%08lx\n", a);
	}
	return result;
}

/*executes a JAVA method in the worker thread */
/* the JAVA Method must not need parameter but can return a value*/
/* ! IRQ must be disabled before calling this function*/
int call_JAVA_method0(ObjectDesc * Object, ThreadDesc * worker, java_method0_t function)
{
	/*int (*function)(ObjectDesc*)) { */
	u4_t *sp;
	int result;
#ifdef KERNEL
	ContextDesc backup_ctx;
#else
	ThreadDesc backup_ctx;
	backup_ctx.contextPtr = &(backup_ctx.context);
#endif

	if (function == NULL)
		sys_panic("null function not supported yet");

	if (worker == NULL)	/* DomainZero? */
	{
		if (!is_executable_addr(function))
		{
			char method_buf[256];
			MethodDesc *near_method = NULL;
			ClassDesc *near_class = NULL;
			if (findMethodNearAddr((u4_t)function, &near_method, &near_class) == 0) {
				methodName2str(near_class, near_method, method_buf, sizeof(method_buf));
				sys_panic("call_JAVA_method0: code pointer %p not executable (nearest method: %s, dist=0x%x)",
				          function, method_buf, (u4_t)function - (u4_t)near_method->code);
			} else {
				sys_panic("call_JAVA_method0: code pointer %p not executable (no method found below)", function);
			}
		}
		return function(Object);
	}
	ASSERTTHREAD(worker);
	if (worker == curthr())
		return function(Object);

	/* switch worker->state from AVAILABLE to RUNNING */
	if (!cas((u4_t *) (&worker->state), (u4_t) STATE_AVAILABLE, (u4_t) STATE_RUNNABLE))
		sys_panic("the worker thread %d.%d (%s) is not AVAILABLE (state=%d)\n", TID(worker), worker->name, worker->state);

	/* prepare worker thread */
	sp = worker->stackTop;
	stack_push(&sp, (int) &backup_ctx);
	stack_push(&sp, (int) curthr());
	stack_push(&sp, (int) Object);
	stack_push(&sp, (int) return_from_java0);
	worker->context[PCB_ESP] = (long) sp;
	worker->context[PCB_EIP] = (long) function;
	if (!is_executable_addr(function))
		sys_panic("call_JAVA_method0: code pointer %p not executable (stale method->code?)", function);

	/* activate worker thread */
	result = call_java(&backup_ctx, worker);
	worker->state = STATE_AVAILABLE;
	return result;
}


/*executes a JAVA method in the worker thread */
/* the JAVA Method can have one parameter and can return a value*/
/* ! IRQ must be disabled before calling this function*/
int call_JAVA_method1(ObjectDesc * Object, ThreadDesc * worker, java_method1_t function,
		      /*int (*function)(ObjectDesc*,long), */
		      long param)
{
	jint *sp;
	int result;
#ifdef KERNEL
	ContextDesc backup_ctx;
#else
	ThreadDesc backup_ctx;
	backup_ctx.contextPtr = &(backup_ctx.context);
#endif

	if (function == NULL)	/* method not implemented */
		// sys_panic("null function not supportet yet");
		return JNI_FALSE;

	if (worker == NULL)	/* DomainZero? */
	{
		if (!is_executable_addr(function))
		{
			char method_buf[256];
			MethodDesc *near_method = NULL;
			ClassDesc *near_class = NULL;
			if (findMethodNearAddr((u4_t)function, &near_method, &near_class) == 0) {
				methodName2str(near_class, near_method, method_buf, sizeof(method_buf));
				sys_panic("call_JAVA_method1: code pointer %p not executable (nearest method: %s, dist=0x%x)",
				          function, method_buf, (u4_t)function - (u4_t)near_method->code);
			} else {
				sys_panic("call_JAVA_method1: code pointer %p not executable (no method found below)", function);
			}
		}
		return function(Object, param);
	}
	ASSERTTHREAD(worker);
	if (worker == curthr())
		return function(Object, param);

	/* switch worker->state from AVAILABLE to RUNNING */
	if (!cas((u4_t *) (&worker->state), (u4_t) STATE_AVAILABLE, (u4_t) STATE_RUNNABLE))
		sys_panic("the worker thread %d.%d (%s) is not AVAILABLE (state=%d)\n", TID(worker), worker->name, worker->state);

	/* prepare worker thread */
	sp = worker->stackTop;
	stack_push(&sp, (int) &backup_ctx);
	stack_push(&sp, (int) curthr());
	stack_push(&sp, param);
	stack_push(&sp, (int) Object);
	stack_push(&sp, (int) return_from_java1);
	worker->context[PCB_ESP] = (long) sp;
	worker->context[PCB_EIP] = (long) function;
	if (!is_executable_addr(function))
		sys_panic("call_JAVA_method1: code pointer %p not executable (stale method->code?)", function);

	/* activate worker thread */
	result = call_java(&backup_ctx, worker);
	worker->state = STATE_AVAILABLE;
	return result;
}

/*executes a JAVA method in the worker thread */
/* the JAVA Method can have two parameters and may return a value*/
/* ! IRQ must be disabled before calling this function*/
int call_JAVA_method2(ObjectDesc * Object, ThreadDesc * worker, java_method2_t function,
		      /*int (*function)(ObjectDesc*,long,long), */
		      long param1, long param2)
{
	jint *sp;
	int result;
#ifdef KERNEL
	ContextDesc backup_ctx;
#else
	ThreadDesc backup_ctx;
	backup_ctx.contextPtr = &(backup_ctx.context);
#endif

	if (function == NULL)
		sys_panic("null function not supported yet");

	if (worker == NULL)	/* DomainZero? */
	{
		if (!is_executable_addr(function))
		{
			char method_buf[256];
			MethodDesc *near_method = NULL;
			ClassDesc *near_class = NULL;
			if (findMethodNearAddr((u4_t)function, &near_method, &near_class) == 0) {
				methodName2str(near_class, near_method, method_buf, sizeof(method_buf));
				sys_panic("call_JAVA_method2: code pointer %p not executable (nearest method: %s, dist=0x%x)",
				          function, method_buf, (u4_t)function - (u4_t)near_method->code);
			} else {
				sys_panic("call_JAVA_method2: code pointer %p not executable (no method found below)", function);
			}
		}
		return function(Object, param1, param2);
	}
	ASSERTTHREAD(worker);
	if (worker == curthr())
		return function(Object, param1, param2);

	/* switch worker->state from AVAILABLE to RUNNING */
	if (!cas((u4_t *) (&worker->state), (u4_t) STATE_AVAILABLE, (u4_t) STATE_RUNNABLE))
		sys_panic("the worker thread %d.%d (%s) is not AVAILABLE (state=%d)\n", TID(worker), worker->name, worker->state);

	/* prepare worker thread */
	sp = worker->stackTop;
	stack_push(&sp, (int) &backup_ctx);
	stack_push(&sp, (int) curthr());
	stack_push(&sp, param2);
	stack_push(&sp, param1);
	stack_push(&sp, (int) Object);
	stack_push(&sp, (int) return_from_java2);
	worker->context[PCB_ESP] = (long) sp;
	worker->context[PCB_EIP] = (long) function;
	if (!is_executable_addr(function))
		sys_panic("call_JAVA_method2: code pointer %p not executable (stale method->code?)", function);

	/* activate worker thread */
	result = call_java(&backup_ctx, worker);
	worker->state = STATE_AVAILABLE;
	return result;
}

/****************************************************************/
void never_return(void)
{
	asm(".global never_return_end;" " never_return_end:");
	for (;;) {
		__asm__ volatile ("cli; hlt");
	}
}

/* ! IRQ must be disabled before calling this function*/
void destroy_call_JAVA_function(ObjectDesc * Object, ThreadDesc * worker, java_method0_t function, long eflags)
{
	jint *sp;
	ASSERTTHREAD(worker);
	ASSERT(function != NULL)

	/* switch worker->state from AVAILABLE to RUNNING */
	if (!cas((u4_t *) (&worker->state), (u4_t) STATE_AVAILABLE, (u4_t) STATE_RUNNABLE))
		sys_panic("the worker thread %d.%d (%s) is not AVAILABLE (state=%d)\n", TID(worker), worker->name, worker->state);

	/* prepare worker thread */
	sp = worker->stackTop;
	stack_push(&sp, (int) Object);
	stack_push(&sp, (int) never_return);
	worker->context[PCB_ESP] = (long) sp;
	worker->context[PCB_EIP] = (long) function;
	if (!is_executable_addr(function))
		sys_panic("destroy_call_JAVA_function: code pointer %p not executable (stale method->code?)", function);
#ifdef KERNEL
	worker->context[PCB_EFLAGS] = eflags;
#else
	if (eflags == CALL_WITH_ENABLED_IRQS)
		sigdelset(&(worker->sigmask), SIGALRM);
	else
		sigaddset(&(worker->sigmask), SIGALRM);
#endif
	/* activate worker thread */
	destroy_call_java(worker);
}

void destroy_call_JAVA_method1(ObjectDesc * Object, ThreadDesc * worker, java_method1_t function, long param, long eflags)
{
	jint *sp;
	/*printf("destroy_call_JAVA_method1 called\n"); */
	ASSERTTHREAD(worker);
	ASSERT(function != NULL)

	/* switch worker->state from AVAILABLE to RUNNING */
	if (!cas((u4_t *) (&worker->state), (u4_t) STATE_AVAILABLE, (u4_t) STATE_RUNNABLE))
		sys_panic("the worker thread (%d.d) is not AVAILABLE\n", TID(worker));

	/* prepare worker thread */
	sp = worker->stackTop;
	stack_push(&sp, param);
	stack_push(&sp, (int) Object);
	stack_push(&sp, (int) never_return);
	worker->context[PCB_ESP] = (long) sp;
	worker->context[PCB_EIP] = (long) function;
	if (!is_executable_addr(function))
		sys_panic("destroy_call_JAVA_method1: code pointer %p not executable (stale method->code?)", function);
#ifdef KERNEL
	worker->context[PCB_EFLAGS] = eflags;
#else
	if (eflags == CALL_WITH_ENABLED_IRQS)
		sigdelset(&(worker->sigmask), SIGALRM);
	else
		sigaddset(&(worker->sigmask), SIGALRM);
#endif

	/* activate worker thread */
	destroy_call_java(worker);
}

void destroy_call_JAVA_method2(ObjectDesc * Object, ThreadDesc * worker, java_method2_t function, long param1, long param2,
			       long eflags)
{
	jint *sp;
	/*printf("destroy_call_JAVA_method2 called\n"); */
	ASSERTTHREAD(worker);
	ASSERT(function != NULL)

	/* switch worker->state from AVAILABLE to RUNNING */
	if (!cas((u4_t *) (&worker->state), (u4_t) STATE_AVAILABLE, (u4_t) STATE_RUNNABLE))
		sys_panic("the worker thread %d.%d (%s) is not AVAILABLE (state=%d)\n", TID(worker), worker->name, worker->state);

	/* prepare worker thread */
	sp = worker->stackTop;
	stack_push(&sp, param2);
	stack_push(&sp, param1);
	stack_push(&sp, (int) Object);
	stack_push(&sp, (int) never_return);
	worker->context[PCB_ESP] = (long) sp;
	worker->context[PCB_EIP] = (long) function;
	if (!is_executable_addr(function))
		sys_panic("destroy_call_JAVA_method2: code pointer %p not executable (stale method->code?)", function);
#ifdef KERNEL
	worker->context[PCB_EFLAGS] = eflags;
#else
	if (eflags == CALL_WITH_ENABLED_IRQS)
		sigdelset(&(worker->sigmask), SIGALRM);
	else
		sigaddset(&(worker->sigmask), SIGALRM);
#endif

	/* activate worker thread */
	destroy_call_java(worker);
}

//#endif /* JAVASCHEDULER */
