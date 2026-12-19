#include "all.h"


/*
 * DebugChannel DEP
 */
jint debug_read(ObjectDesc * self)
{
	return 'x';
}

void debug_write(ObjectDesc * self, jint c)
{
#ifndef NO_DEBUG_OUT
	if (c >= 10 && c <= 127) {
#ifndef KERNEL
		printf("%c", c);
#else
		ser_putchar(debug_port, c);
#endif
	} else {
		//         debugl(("DEBUG WRITE %lx %ld (%c)\n",(jint)self,c,(char)c));
	}
#endif				/* NO_DEBUG_OUT */
}

void debug_writeBuf(ObjectDesc * self, ArrayDesc * arr, jint off, jint len)
{
#ifndef NO_DEBUG_OUT
#ifndef SMP
	jint i;
#ifdef ALL_ARRAYS_32BIT
	u4_t *field = (u4_t *) (arr->data);
#else
	u1_t *field = (u1_t *) (arr->data);
#endif

	DISABLE_IRQ;
	for (i = off; i < off + len; i++) {
		debug_write(self, field[i]);
	}
	RESTORE_IRQ;
#else				/* use a spinlock to prevent trouble with other CPUs */
	static spinlock_t printf_lock = SPIN_LOCK_UNLOCKED;
	jint i;
#ifdef ALL_ARRAYS_32BIT
	u4_t *field = (u4_t *) (arr->data);
#else
	u1_t *field = (u1_t *) (arr->data);
#endif

	DISABLE_IRQ;
	spin_lock(&printf_lock);
	for (i = off; i < off + len; i++) {
		debug_write(self, field[i]);
	}
	spin_unlock(&printf_lock);
	RESTORE_IRQ;
#endif
#endif				/* NO_DEBUG_OUT */
}

/*
 * The boot log (see ser_putchar): positions count the bytes written since boot.
 * readLog copies the bytes from pos on into b[off..off+len) and returns how many
 * it copied, or -1 if pos is older than getLogStart() (overwritten).
 */
jint debug_getLogStart(ObjectDesc * self)
{
	return (jint) bootlog_start();
}

jint debug_getLogEnd(ObjectDesc * self)
{
	return (jint) bootlog_end();
}

jint debug_readLog(ObjectDesc * self, jint pos, ArrayDesc * arr, jint off, jint len)
{
	jint i, n;
	u4_t start, end;
#ifdef ALL_ARRAYS_32BIT
	u4_t *field;
#else
	u1_t *field;
#endif

	if (arr == NULL || pos < 0 || off < 0 || len < 0 || off > arr->size - len)
		return 0;
#ifdef ALL_ARRAYS_32BIT
	field = (u4_t *) (arr->data);
#else
	field = (u1_t *) (arr->data);
#endif
	/* DISABLE_IRQ opens a block that RESTORE_IRQ closes: no return in between */
	DISABLE_IRQ;
	start = bootlog_start();
	end = bootlog_end();
	if ((u4_t) pos < start) {
		n = -1;
	} else {
		n = (u4_t) pos >= end ? 0 : (jint) (end - (u4_t) pos);
		if (n > len)
			n = len;
		for (i = 0; i < n; i++)
			field[off + i] = (jbyte) bootlog_at((u4_t) pos + i);
	}
	RESTORE_IRQ;
	return n;
}

MethodInfoDesc debugChannelMethods[] = {
	{"read", "", (code_t) debug_read}
	,
	{"write", "", debug_write}
	,
	{"writeBuf", "", debug_writeBuf}
	,
	{"getLogStart", "", (code_t) debug_getLogStart}
	,
	{"getLogEnd", "", (code_t) debug_getLogEnd}
	,
	{"readLog", "", (code_t) debug_readLog}
	,
};

static ClassDesc *debugChannelClass;
static jbyte debugChannelTypeMap[] = { 0 };

void init_debugchannel_portal()
{
	debugChannelClass =
	    init_zero_class("jx/zero/debug/DebugChannel", debugChannelMethods, sizeof(debugChannelMethods), 1,
			    debugChannelTypeMap, "<jx/zero/debug/DebugChannel>");


	/* init debug channels */

	init_zero_dep_without_thread("jx/zero/debug/DebugChannel", "DebugChannel0", debugChannelMethods,
				     sizeof(debugChannelMethods), "<jx/zero/debug/DebugChannel>");

}
