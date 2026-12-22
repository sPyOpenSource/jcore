/*
 * The random number generator of the processor: RDSEED (Intel since Broadwell, AMD since Zen) or
 * RDRAND (Intel since Ivy Bridge).
 */
#include "all.h"

#define SOURCE_UNKNOWN 0
#define SOURCE_NONE    1
#define SOURCE_RDRAND  2
#define SOURCE_RDSEED  3

/* RDRAND fails ten times in a row only if it is broken (Intel SDM 1, 7.3.17.1) */
#define RDRAND_TRIES 10
/* RDSEED may be empty for a while, above all if several processors use it */
#define RDSEED_TRIES 200

extern SharedLibDesc *zeroLib;

static jint randomSource = SOURCE_UNKNOWN;

static void randomCpuid(u4_t leaf, u4_t * a, u4_t * b, u4_t * c)
{
	u4_t d;
	asm volatile ("cpuid":"=a" (*a), "=b"(*b), "=c"(*c), "=d"(d):"a"(leaf), "c"(0));
}

/* Both return 0 if there was no number. The bytes are "rdrand %eax" and "rdseed %eax". */
static int rdrand(u4_t * value)
{
	unsigned char ok;
	asm volatile (".byte 0x0f,0xc7,0xf0; setc %1":"=a" (*value), "=qm"(ok)::"cc");
	return ok;
}

static int rdseed(u4_t * value)
{
	unsigned char ok;
	asm volatile (".byte 0x0f,0xc7,0xf8; setc %1":"=a" (*value), "=qm"(ok)::"cc");
	return ok;
}

static int randomWord(jint source, u4_t * value)
{
	jint i;
	if (source == SOURCE_RDSEED) {
		for (i = 0; i < RDSEED_TRIES; i++) {
			if (rdseed(value))
				return 1;
			asm volatile ("pause");
		}
		/* each processor with RDSEED has RDRAND as well */
	}
	for (i = 0; i < RDRAND_TRIES; i++) {
		if (rdrand(value))
			return 1;
	}
	return 0;
}

/* Some AMD processors say "ok" and always give the same number after a suspend */
static int isStuck(jint source)
{
	u4_t first, value;
	jint i;
	if (!randomWord(source, &first))
		return 1;
	for (i = 0; i < 8; i++) {
		if (!randomWord(source, &value))
			return 1;
		if (value != first)
			return 0;
	}
	return 1;
}

static jint findRandomSource()
{
	u4_t highest, a, b, c;
	jint source = SOURCE_NONE;
	/* no check for CPUID itself: the kernel needs a time stamp counter anyway */
	randomCpuid(0, &highest, &b, &c);
	if (highest >= 1) {
		randomCpuid(1, &a, &b, &c);
		if (c & (1 << 30)) {
			source = SOURCE_RDRAND;
			if (highest >= 7) {
				randomCpuid(7, &a, &b, &c);
				if (b & (1 << 18))
					source = SOURCE_RDSEED;
			}
		}
	}
	if (source != SOURCE_NONE && isStuck(source))
		source = SOURCE_NONE;
	return source;
}

/* Fills the array. Returns how many numbers there are, fewer than its length if the source fails. */
jint hardwarerandom_read(ObjectDesc * self, ArrayDesc * words)
{
	jint i;
	CHECK_NULL_PTR(words);
	if (randomSource == SOURCE_UNKNOWN)
		randomSource = findRandomSource();
	if (randomSource == SOURCE_NONE)
		return 0;
	for (i = 0; i < words->size; i++) {
		u4_t value;
		if (!randomWord(randomSource, &value))
			break;
		words->data[i] = value;
	}
	return i;
}

MethodInfoDesc hardwareRandomMethods[] = {
	{"read", "", (code_t) hardwarerandom_read}
	,
};

void init_hardwarerandom_portal()
{
	/* A zero library from before this portal must not stop the boot */
	if (findClassDescInSharedLib(zeroLib, "jx/zero/HardwareRandom") == NULL)
		return;
	init_zero_dep_without_thread("jx/zero/HardwareRandom", "HardwareRandom", hardwareRandomMethods, sizeof(hardwareRandomMethods),
				     "<jx/zero/HardwareRandom>");
}
