/*
 * What a graphics driver outside of the kernel needs: the PCI configuration of the graphics
 * device, a clock with the real speed, and a way to announce a new mode, so that FBEmulation
 * and the text console (a panic!) use the right frame buffer.
 */
#include "all.h"
#include "debug/fbcon.h"

extern SharedLibDesc *zeroLib;

u4_t pci_config_read32(int bus, int dev, int fn, int reg);
int multiboot_has_option(const char *option);
#ifdef FRAMEBUFFER_EMULATION
void fbemulation_modeChanged(u4_t address, jint width, jint height, jint bytesPerLine, jint bitsPerPixel);
#endif

#define INFO_WORDS 11
static u4_t info[INFO_WORDS];
static u4_t cyclesPerMilli = 0;	/* 0: unknown */

#define PIT_HZ       1193182
#define PIT_CHANNEL2 0x42
#define PIT_COMMAND  0x43
#define SPEAKER_PORT 0x61
#define MEASURE_MS   10

static inline void displayOutb(u2_t port, u1_t value)
{
	asm volatile ("outb %0,%1"::"a" (value), "Nd"(port));
}

static inline u1_t displayInb(u2_t port)
{
	u1_t value;
	asm volatile ("inb %1,%0":"=a" (value):"Nd"(port));
	return value;
}

static inline u8_t displayCycles(void)
{
	u8_t c;
	asm volatile ("rdtsc":"=A" (c));
	return c;
}

/* CPU_MHZ is a constant, not the speed of this processor. Measured with timer channel 2, which
 * nothing else uses; the loudspeaker stays off. */
static void measureCycles(void)
{
	u4_t count = PIT_HZ / 1000 * MEASURE_MS;
	u4_t tries;
	u8_t start, cycles;
	u1_t old = displayInb(SPEAKER_PORT);

	displayOutb(SPEAKER_PORT, (old & ~2) | 1);
	displayOutb(PIT_COMMAND, 0xb0);	/* channel 2, low and high byte, mode 0 */
	displayOutb(PIT_CHANNEL2, count & 0xff);
	displayOutb(PIT_CHANNEL2, count >> 8);
	start = displayCycles();
	for (tries = 0; tries < 1000000; tries++)
		if (displayInb(SPEAKER_PORT) & 0x20)
			break;
	cycles = displayCycles() - start;
	displayOutb(SPEAKER_PORT, old);
	/* 50 MHz to 10 GHz, anything else is a timer that does not work */
	if (tries < 1000000 && cycles > (u8_t) 50000 * MEASURE_MS && cycles < (u8_t) 10000000 * MEASURE_MS)
		cyclesPerMilli = (u4_t) cycles / MEASURE_MS;
}

/* See jx.zero.DisplayControl for the meaning. Returns the number of words. */
jint displaycontrol_getInfo(ObjectDesc * self, ArrayDesc * words)
{
	jint i;
	CHECK_NULL_PTR(words);
	for (i = 0; i < words->size && i < INFO_WORDS; i++)
		words->data[i] = info[i];
	return i;
}

jint displaycontrol_millis(ObjectDesc * self)
{
	if (cyclesPerMilli == 0)
		return -1;
	return (jint) ((displayCycles() / cyclesPerMilli) & 0x3fffffff);
}

void displaycontrol_modeChanged(ObjectDesc * self, jint address, jint width, jint height, jint bytesPerLine,
				jint bitsPerPixel)
{
	fbcon_set_mode((u4_t) address, width, height, bytesPerLine, bitsPerPixel);
#ifdef FRAMEBUFFER_EMULATION
	fbemulation_modeChanged((u4_t) address, width, height, bytesPerLine, bitsPerPixel);
#endif
}

/* For the log: which graphics is in this machine, also one that no driver knows */
static void logGraphics(void)
{
	int bus, dev;
	for (bus = 0; bus < 256; bus++) {
		for (dev = 0; dev < 32; dev++) {
			u4_t id = pci_config_read32(bus, dev, 0, 0x00);
			if ((id & 0xffff) == 0xffff || (pci_config_read32(bus, dev, 0, 0x08) >> 24) != 3)
				continue;
			printf("Graphics: %04x:%04x at %02x:%02x.0\n", id & 0xffff, id >> 16, bus, dev);
		}
	}
	printf("Graphics: clock %d kHz%s\n", cyclesPerMilli, info[10] ? ", nogpu" : "");
}

MethodInfoDesc displayControlMethods[] = {
	{"getInfo", "", (code_t) displaycontrol_getInfo}
	,
	{"millis", "", (code_t) displaycontrol_millis}
	,
	{"modeChanged", "", (code_t) displaycontrol_modeChanged}
	,
};

void init_displaycontrol_portal()
{
	/* A zero library from before this portal must not stop the boot */
	if (findClassDescInSharedLib(zeroLib, "jx/zero/DisplayControl") == NULL)
		return;

	/* Read here, while no driver uses the configuration ports. Intel's graphics is always 00:02.0. */
	info[0] = pci_config_read32(0, 2, 0, 0x00);
	info[1] = pci_config_read32(0, 2, 0, 0x08);
	info[2] = pci_config_read32(0, 2, 0, 0x04);
	info[3] = pci_config_read32(0, 2, 0, 0x10);
	info[4] = pci_config_read32(0, 2, 0, 0x14);
	info[5] = pci_config_read32(0, 2, 0, 0x18);
	info[6] = pci_config_read32(0, 2, 0, 0x1c);
	info[7] = pci_config_read32(0, 2, 0, 0x5c);
	info[8] = pci_config_read32(0, 0, 0, 0x50) >> 16;
	info[9] = pci_config_read32(0, 2, 0, 0x2c);
	info[10] = multiboot_has_option("nogpu");
	measureCycles();
	logGraphics();

	init_zero_dep_without_thread("jx/zero/DisplayControl", "DisplayControl", displayControlMethods,
				     sizeof(displayControlMethods), "<jx/zero/DisplayControl>");
}
