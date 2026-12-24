/*
 * Minimal runtime support for the JX loader (load.c) on the ARM32 kernel.
 *
 * The full JX kernel normally provides the allocator, domain bootstrap,
 * java.lang.Object, VM support table and zip reader.  This file provides
 * just enough of those pieces to parse and link zero.jll and jdk.jll into
 * memory in the bare-metal ARM kernel.
 */

#include "all.h"

#ifndef JLL_IMAGE_ADDR
#define JLL_IMAGE_ADDR 0x48000000u
#endif
#ifndef LOADER_HEAP_START
#define LOADER_HEAP_START 0x4c000000u
#endif
#ifndef LOADER_HEAP_END
#define LOADER_HEAP_END   0x5f000000u
#endif

extern void sys_panic(char *msg, ...);

static char *heap_cur = (char *)LOADER_HEAP_START;
static char *heap_end = (char *)LOADER_HEAP_END;

static u4_t heap_used = 0;

static void *heap_alloc(u4_t size)
{
	u4_t aligned = (size + 15u) & ~15u;
	void *p;
	if (aligned < size || (u4_t)heap_cur + aligned < (u4_t)heap_cur ||
	    heap_cur + aligned > heap_end) {
		sys_panic("loader heap exhausted (need %d, used %d)", size, heap_used);
	}
	p = heap_cur;
	heap_cur += aligned;
	heap_used += aligned;
	return p;
}

/* ------------------------------------------------------------------------- */
/* Allocator entry points used by load.c                                    */
/* ------------------------------------------------------------------------- */

void *jxmalloc(u4_t size MEMTYPE_INFO)
{
	return heap_alloc(size);
}

void *jxmalloc_align(u4_t size_blk, u4_t align, u4_t **start MEMTYPE_INFO)
{
	u4_t size = size_blk * BLOCKSIZE;
	u4_t a = align ? align : 1;
	char *p;
	if (a > 16) {
		/* keep it simple: align heap_cur up */
		u4_t cur = (u4_t)heap_cur;
		u4_t next = (cur + a - 1) & ~(a - 1);
		if (next < cur || (char *)next > heap_end)
			sys_panic("loader heap align failed");
		heap_cur = (char *)next;
	}
	p = heap_alloc(size);
	if (start)
		*start = (u4_t *)p;
	return p;
}

void jxfree(void *addr, u4_t size MEMTYPE_INFO)
{
	(void)addr;
	(void)size;
}

void jxmalloc_stat(void)
{
}

char *malloc_code(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

u4_t *malloc_threadstack(DomainDesc *domain, u4_t size, u4_t align)
{
	(void)domain;
	(void)align;
	return (u4_t *)heap_alloc(size);
}

void free_threadstack(DomainDesc *domain, u4_t *m, u4_t size)
{
	(void)domain;
	(void)m;
	(void)size;
}

TempMemory *jxmalloc_tmp(u4_t size)
{
	TempMemory *t;
	u4_t total = size + sizeof(TempMemory);
	char *m = (char *)heap_alloc(total);
	t = (TempMemory *)m;
	t->size = total;
	t->start = m;
	t->free = m + sizeof(TempMemory);
	t->border = m + total;
	return t;
}

void jxfree_tmp(TempMemory *m)
{
	(void)m;
}

LibDesc *malloc_libdesc(DomainDesc *domain)
{
	(void)domain;
	return (LibDesc *)heap_alloc(sizeof(LibDesc));
}

ClassDesc *malloc_classdesc(DomainDesc *domain, u4_t namelen)
{
	char *m;
	ClassDesc *cd;
	(void)domain;
	m = (char *)heap_alloc(sizeof(ClassDesc) + namelen);
	memset(m, 0, sizeof(ClassDesc) + namelen);
	cd = (ClassDesc *)m;
	cd->name = m + sizeof(ClassDesc);
	return cd;
}

PrimitiveClassDesc *malloc_primitiveclassdesc(DomainDesc *domain, u4_t namelen)
{
	char *m;
	PrimitiveClassDesc *cd;
	(void)domain;
	m = (char *)heap_alloc(sizeof(PrimitiveClassDesc) + namelen);
	memset(m, 0, sizeof(PrimitiveClassDesc) + namelen);
	cd = (PrimitiveClassDesc *)m;
	cd->name = m + sizeof(PrimitiveClassDesc);
	return cd;
}

ArrayClassDesc *malloc_arrayclassdesc(DomainDesc *domain, u4_t namelen)
{
	char *m;
	ArrayClassDesc *cd;
	u4_t vtoff;
	(void)domain;
	/* Keep the vtable 4-byte aligned; the class pointer sits at vtable[-1]. */
	vtoff = (sizeof(ArrayClassDesc) + namelen + 4 + 3) & ~3u;
	m = (char *)heap_alloc(vtoff + 11 * sizeof(code_t));
	memset(m, 0, sizeof(ArrayClassDesc) + namelen);
	cd = (ArrayClassDesc *)m;
	cd->name = m + sizeof(ArrayClassDesc);
	cd->vtable = (code_t *)(m + vtoff);
	return cd;
}

Class *malloc_class(DomainDesc *domain)
{
	(void)domain;
	return (Class *)heap_alloc(sizeof(Class));
}

Class *malloc_classes(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (Class *)heap_alloc(sizeof(Class) * number);
}

MethodDesc *malloc_methoddesc(DomainDesc *domain)
{
	(void)domain;
	return (MethodDesc *)heap_alloc(sizeof(MethodDesc));
}

MethodDesc *malloc_methoddescs(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (MethodDesc *)heap_alloc(sizeof(MethodDesc) * number);
}

ExceptionDesc *malloc_exceptiondescs(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (ExceptionDesc *)heap_alloc(sizeof(ExceptionDesc) * number);
}

ClassDesc *malloc_classdescs(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (ClassDesc *)heap_alloc(sizeof(ClassDesc) * number);
}

char **malloc_vtableSym(DomainDesc *domain, u4_t vtablelen)
{
	(void)domain;
	return (char **)heap_alloc(vtablelen * 3 * sizeof(char *));
}

MethodDesc *malloc_methods(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (MethodDesc *)heap_alloc(number * sizeof(MethodDesc));
}

MethodDesc **malloc_methodVtable(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (MethodDesc **)heap_alloc(number * sizeof(MethodDesc *));
}

ClassDesc **malloc_classdesctable(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (ClassDesc **)heap_alloc(number * sizeof(ClassDesc *));
}

SharedLibDesc **malloc_sharedlibdesctable(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (SharedLibDesc **)heap_alloc(number * sizeof(SharedLibDesc *));
}

FieldDesc *malloc_fielddescs(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (FieldDesc *)heap_alloc(sizeof(FieldDesc) * number);
}

char **malloc_tmp_stringtable(DomainDesc *domain, TempMemory *mem, u4_t number)
{
	char *m;
	char *n;
	(void)domain;
	number *= sizeof(char *);
	n = mem->free + number;
	if (n > mem->border)
		sys_panic("loader temp space not sufficient");
	m = mem->free;
	mem->free = n;
	return (char **)m;
}

code_t *malloc_vtable(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (code_t *)heap_alloc(number * sizeof(code_t));
}

SharedLibDesc *malloc_sharedlibdesc(DomainDesc *domain, u4_t namelen)
{
	char *m;
	SharedLibDesc *sl;
	(void)domain;
	m = (char *)heap_alloc(sizeof(SharedLibDesc) + namelen);
	memset(m, 0, sizeof(SharedLibDesc) + namelen);
	sl = (SharedLibDesc *)m;
	sl->name = m + sizeof(SharedLibDesc);
	return sl;
}

char *malloc_string(DomainDesc *domain, u4_t len)
{
	(void)domain;
	return (char *)heap_alloc((len + 1) * sizeof(char));
}

char *malloc_staticsmap(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

char *malloc_objectmap(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

char *malloc_argsmap(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

SymbolDesc **malloc_symboltable(DomainDesc *domain, u4_t len)
{
	(void)domain;
	return (SymbolDesc **)heap_alloc(sizeof(SymbolDesc *) * len);
}

SymbolDesc *malloc_symbol(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (SymbolDesc *)heap_alloc(size);
}

char *malloc_stackmap(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

char *malloc_proxycode(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

char *malloc_cpudesc(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (char *)heap_alloc(size);
}

ByteCodeDesc *malloc_bytecodetable(DomainDesc *domain, u4_t len)
{
	(void)domain;
	return (ByteCodeDesc *)heap_alloc(sizeof(ByteCodeDesc) * len);
}

SourceLineDesc *malloc_sourcelinetable(DomainDesc *domain, u4_t len)
{
	(void)domain;
	return (SourceLineDesc *)heap_alloc(sizeof(SourceLineDesc) * len);
}

u4_t *malloc_staticfields(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (u4_t *)heap_alloc(number * 4);
}

struct meta_s *malloc_metatable(DomainDesc *domain, u4_t number)
{
	(void)domain;
	return (struct meta_s *)heap_alloc(number * sizeof(struct meta_s));
}

u1_t *malloc_nativecode(DomainDesc *domain, u4_t size)
{
	(void)domain;
	return (u1_t *)heap_alloc(size + 16); /* heap_alloc is 16-byte aligned */
}

/* ------------------------------------------------------------------------- */
/* Object / array allocation                                                */
/* ------------------------------------------------------------------------- */

u4_t *specialAllocStaticFields(DomainDesc *domain, int numberFields)
{
	return malloc_staticfields(domain, numberFields);
}

ObjectDesc *allocObjectInDomain(DomainDesc *domain, ClassDesc *c)
{
	u4_t sz = sizeof(ObjectDesc) + (c ? c->instanceSize * 4 : 0);
	ObjectDesc *o = (ObjectDesc *)heap_alloc(sz);
	(void)domain;
	memset(o, 0, sz);
	if (c)
		o->vtable = (code_t *)c->vtable;
	return o;
}

ObjectDesc *specialAllocObject(ClassDesc *c)
{
	return allocObjectInDomain(domainZero, c);
}

ArrayDesc *allocArrayInDomain(DomainDesc *domain, ClassDesc *type, jint size)
{
	u4_t n = (size < 0) ? 0 : (u4_t)size;
	u4_t sz = sizeof(ArrayDesc) + (n > 0 ? (n - 1) * 4 : 0);
	ArrayDesc *a;
	(void)domain;
	if (size < 0)
		sys_panic("negative array size");
	a = (ArrayDesc *)heap_alloc(sz);
	memset(a, 0, sz);
	a->vtable = array_vtable;
	a->size = size;
	a->arrayClass = type;
	return a;
}

ArrayDesc *specialAllocArray(ClassDesc *elemClass, jint size)
{
	return allocArrayInDomain(domainZero, elemClass, size);
}

ArrayDesc *vmSpecialAllocArray(ClassDesc *elemClass0, jint size)
{
	return specialAllocArray(elemClass0, size);
}

ArrayDesc *vmSpecialAllocMultiArray(ClassDesc *elemClass, jint dim, jint sizes)
{
	(void)elemClass;
	(void)dim;
	(void)sizes;
	sys_panic("vmSpecialAllocMultiArray not supported in loader");
	return NULL;
}

/* ------------------------------------------------------------------------- */
/* Exception / VM support stubs                                             */
/* ------------------------------------------------------------------------- */

void exceptionHandler(jint *p)
{
	(void)p;
	sys_panic("JX exception handled during load");
}

void exceptionHandlerMsg(jint *p, char *msg)
{
	(void)p;
	sys_panic("JX exception: %s", msg);
}

void throw_StackOverflowError(void)
{
	sys_panic("stack overflow during load");
}

jint callnative_special(jint *params, ObjectDesc *obj, code_t f, jint numParams)
{
	(void)params; (void)obj; (void)f; (void)numParams;
	return 0;
}

jint callnative_static(jint *params, code_t f, jint params_size)
{
	(void)params; (void)f; (void)params_size;
	return 0;
}

static void loader_vm_stub(void)
{
}

vm_fkt_table_t vmsupport[] = {
	{"vm_unsupported", 0, (code_t)loader_vm_stub},
	{"vm_instanceof", 0, (code_t)loader_vm_stub},
	{"nil", 0, (code_t)loader_vm_stub},
	{"vm_breakpoint", 0, (code_t)loader_vm_stub},
	{"vm_getclassname", 0, (code_t)loader_vm_stub},
	{"vm_getinstancesize", 0, (code_t)loader_vm_stub},
	{"vm_isprimitive", 0, (code_t)loader_vm_stub},
	{"vm_monitorenter", 0, (code_t)loader_vm_stub},
	{"vm_monitorexit", 0, (code_t)loader_vm_stub},
	{"vm_checkcast", 0, (code_t)loader_vm_stub},
	{"vm_test_cinit", 0, (code_t)loader_vm_stub},
	{"vm_getStaticsAddr", 0, (code_t)loader_vm_stub},
	{"vm_getStaticsAddr2", 0, (code_t)loader_vm_stub},
	{"vm_spinlock", 0, (code_t)loader_vm_stub},
	{"vm_arraycopy", 0, (code_t)loader_vm_stub},
	{"vm_arraycopy_right", 0, (code_t)loader_vm_stub},
	{"vm_arraycopy_left", 0, (code_t)loader_vm_stub},
	{"vm_getnaming", 0, (code_t)loader_vm_stub},
	{"vm_stackoverflow", 0, (code_t)loader_vm_stub},
	{"vm_arrindex", 0, (code_t)loader_vm_stub},
	{"vm_nullchk", 0, (code_t)loader_vm_stub},
	{"vm_arith", 0, (code_t)loader_vm_stub},
	{"vm_put_field32", 0, (code_t)loader_vm_stub},
	{"vm_put_array_field32", 0, (code_t)loader_vm_stub},
	{"vm_put_static_field32", 0, (code_t)loader_vm_stub},
};
jint numberVMOperations = sizeof(vmsupport) / sizeof(vmsupport[0]);

ThreadDesc *__current[MAX_NR_CPUS];
static ThreadDesc loader_thread;

/* ------------------------------------------------------------------------- */
/* java.lang.Object and array vtable prototype                              */
/* ------------------------------------------------------------------------- */

static code_t array_vtable_storage[16];
code_t *array_vtable = array_vtable_storage;

static void loader_object_stub(void)
{
}

struct loader_object_method {
	const char *name;
	const char *sig;
};

static const struct loader_object_method loader_object_methods[] = {
	{"getClass", "()Ljava/lang/Class;"},
	{"hashCode", "()I"},
	{"clone", "()Ljava/lang/Object;"},
	{"wait", "()V"},
	{"wait", "(J)V"},
	{"wait", "(JI)V"},
	{"notify", "()V"},
	{"notifyAll", "()V"},
	{"toString", "()Ljava/lang/String;"},
	{"equals", "(Ljava/lang/Object;)Z"},
	{"finalize", "()V"},
};
#define LOADER_OBJECT_NMETHODS \
	((int)(sizeof(loader_object_methods) / sizeof(loader_object_methods[0])))

static MethodDesc loader_object_constructor;

void findClassDescAndMethodInObject(SharedLibDesc *lib, char *classname,
				    char *methodname, char *signature,
				    ClassDesc **classFound, MethodDesc **methodFound)
{
	int j;
	(void)lib;
	(void)classname;
	*classFound = NULL;
	*methodFound = NULL;

	if (strcmp(methodname, "<init>") == 0 &&
	    strcmp(signature, "()V") == 0) {
		*classFound = java_lang_Object;
		*methodFound = &loader_object_constructor;
		return;
	}
	for (j = 0; j < LOADER_OBJECT_NMETHODS; j++) {
		if (strcmp(methodname, loader_object_methods[j].name) == 0 &&
		    strcmp(signature, loader_object_methods[j].sig) == 0) {
			*classFound = java_lang_Object;
			*methodFound = &java_lang_Object->methods[j];
			return;
		}
	}
}

static void loader_init_object_class(void)
{
	int j;
	int n = LOADER_OBJECT_NMETHODS;
	MethodDesc *m;

	java_lang_Object = malloc_classdesc(domainZero, strlen("java/lang/Object") + 1);
	java_lang_Object->classType = CLASSTYPE_CLASS;
	strcpy(java_lang_Object->name, "java/lang/Object");
	java_lang_Object->definingLib = NULL;
	java_lang_Object->superclass = NULL;
	java_lang_Object->instanceSize = 0;
	java_lang_Object->vtableSize = n;
	java_lang_Object->numberOfMethods = n;
	java_lang_Object->vtableSym = malloc_vtableSym(domainZero, n);
	java_lang_Object->methods = malloc_methods(domainZero, n);
	java_lang_Object->methodVtable = malloc_methodVtable(domainZero, n);
	memset(java_lang_Object->methods, 0, sizeof(MethodDesc) * n);
	m = java_lang_Object->methods;

	memset(&loader_object_constructor, 0, sizeof(loader_object_constructor));
	loader_object_constructor.name = "<init>";
	loader_object_constructor.signature = "()V";
	loader_object_constructor.objectDesc_flags = OBJFLAGS_EXTERNAL_METHOD;
	loader_object_constructor.code = (code_t)loader_object_stub;

	for (j = 0; j < n; j++) {
		java_lang_Object->vtableSym[j * 3] = "java/lang/Object";
		java_lang_Object->vtableSym[j * 3 + 1] =
		    (char *)loader_object_methods[j].name;
		java_lang_Object->vtableSym[j * 3 + 2] =
		    (char *)loader_object_methods[j].sig;
		m[j].name = (char *)loader_object_methods[j].name;
		m[j].signature = (char *)loader_object_methods[j].sig;
		m[j].objectDesc_flags = OBJFLAGS_EXTERNAL_METHOD;
		m[j].code = (code_t)loader_object_stub;
		java_lang_Object->methodVtable[j] = &m[j];
	}

	createVTable(domainZero, java_lang_Object);
	for (j = 0; j < n; j++)
		java_lang_Object->vtable[j] = m[j].code;

	java_lang_Object_class = malloc_class(domainZero);
	memset(java_lang_Object_class, 0, sizeof(Class));
	java_lang_Object_class->objectDesc_flags = OBJFLAGS_EXTERNAL_CLASS;
	java_lang_Object_class->classDesc = java_lang_Object;
	java_lang_Object_class->superclass = NULL;
	java_lang_Object_class->staticFields = NULL;
}

/* ------------------------------------------------------------------------- */
/* JLL container image reader (loaded by QEMU -device loader)               */
/* ------------------------------------------------------------------------- */

static u4_t rd32(const char *p)
{
	const unsigned char *b = (const unsigned char *)p;
	return (u4_t)b[0] | ((u4_t)b[1] << 8) |
	       ((u4_t)b[2] << 16) | ((u4_t)b[3] << 24);
}

char *loader_read_codefile(char *filename, jint *size)
{
	char *base = (char *)JLL_IMAGE_ADDR;
	const char *p;
	u4_t count, i;
	u4_t namelen = strlen(filename);

	if (base[0] != 'J' || base[1] != 'L' || base[2] != 'L' ||
	    base[3] != '1') {
		sys_panic("JLL image missing at 0x%x", (u4_t)JLL_IMAGE_ADDR);
	}
	count = rd32(base + 4);
	p = base + 8;
	for (i = 0; i < count; i++) {
		u4_t nlen = rd32(p);
		u4_t dlen = rd32(p + 4);
		u4_t off = rd32(p + 8);
		const char *name = p + 12;
		u4_t j;
		int same = (nlen == namelen);
		if (same) {
			for (j = 0; j < nlen; j++) {
				if (name[j] != filename[j]) {
					same = 0;
					break;
				}
			}
		}
		if (same) {
			*size = (jint)dlen;
			return base + off;
		}
		p += 12 + ((nlen + 3) & ~3u);
	}
	return NULL;
}

/* ------------------------------------------------------------------------- */
/* Loader bootstrap                                                         */
/* ------------------------------------------------------------------------- */

static void loader_init(void)
{
	domainZero->id = 0;
	domainZero->domainName = "DomainZero";
	domainZero->state = DOMAIN_STATE_ACTIVE;
	domainZero->maxNumberOfLibs = MAX_NUMBER_LIBS;
	domainZero->numberOfLibs = 0;
	domainZero->arrayClasses = NULL;
	domainZero->cur_code = -1;
	domainZero->code_bytes = CODE_BYTES;
	domainZero->libs = (LibDesc **)heap_alloc(MAX_NUMBER_LIBS * sizeof(LibDesc *));
	memset(domainZero->libs, 0, MAX_NUMBER_LIBS * sizeof(LibDesc *));
	domainZero->ndx_libs = (LibDesc **)heap_alloc(MAX_NUMBER_LIBS * sizeof(LibDesc *));
	memset(domainZero->ndx_libs, 0, MAX_NUMBER_LIBS * sizeof(LibDesc *));
	domainZero->sfields = (jint **)heap_alloc(MAX_NUMBER_LIBS * sizeof(jint *));
	memset(domainZero->sfields, 0, MAX_NUMBER_LIBS * sizeof(jint *));

	/* make curthr()/curdom() safe for any helper that needs them */
	memset(&loader_thread, 0, sizeof(loader_thread));
	loader_thread.domain = domainZero;
	__current[0] = &loader_thread;

	initPrimitiveClasses();
	loader_init_object_class();

	dprintf("[loader] heap %x..%x\n", (u4_t)LOADER_HEAP_START,
		(u4_t)LOADER_HEAP_END);
	dprintf("[loader] jll image at %x\n", (u4_t)JLL_IMAGE_ADDR);
}

void loader_load_jlls(void)
{
	LibDesc *zeroLib;
	LibDesc *jdkLib;

	loader_init();

	dprintf("[loader] loading zero.jll ...\n");
	zeroLib = load(domainZero, "zero.jll");
	dprintf("[loader] zero.jll loaded: classes=%d\n",
		(zeroLib && zeroLib->sharedLib) ? zeroLib->numberOfClasses : -1);

	dprintf("[loader] loading jdk.jll ...\n");
	jdkLib = load(domainZero, "jdk.jll");
	dprintf("[loader] jdk.jll loaded: classes=%d\n",
		(jdkLib && jdkLib->sharedLib) ? jdkLib->numberOfClasses : -1);

	dprintf("[loader] done: domain libs=%d heap used=%d bytes\n",
		domainZero->numberOfLibs, heap_used);
	(void)heap_cur;
	(void)heap_end;
}
