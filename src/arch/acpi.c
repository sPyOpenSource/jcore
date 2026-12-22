/********************************************************************************
 * Switching the computer off with ACPI (sleep state S5).
 *
 * The FADT names the PM1 control registers, and the package \_S5 in the DSDT
 * holds the values that these registers need for "soft off". A full AML
 * interpreter is not needed for this: the package holds only constants.
 *******************************************************************************/

#include "config.h"
#include "all.h"
#include "arch/minic.h"
#include "arch/acpi.h"

#define SCI_EN  0x0001		/* the hardware is in ACPI mode */
#define SLP_EN  0x2000		/* enter the sleep state now */
#define SLP_TYP_SHIFT 10
#define SLP_MASK 0x3c00		/* SLP_TYP and SLP_EN */

#define FADT_DSDT        40
#define FADT_SMI_CMD     48
#define FADT_ACPI_ENABLE 52
#define FADT_PM1A_CNT    64
#define FADT_PM1B_CNT    68
#define FADT_X_DSDT      140
#define FADT_X_PM1A_CNT  172
#define FADT_X_PM1B_CNT  184

void vga_console_restore(void);
void halt_forever(void);

static u4_t smi_cmd, pm1a_cnt, pm1b_cnt;	/* I/O ports, 0: does not exist */
static unsigned char acpi_enable, s5_typ_a, s5_typ_b;

static inline unsigned short pm_in(u4_t port)
{
	unsigned short v;
	asm volatile ("inw %w1,%0":"=a" (v):"Nd"(port));
	return v;
}

static inline void pm_out(u4_t port, unsigned short v)
{
	asm volatile ("outw %0,%w1"::"a" (v), "Nd"(port));
}

/* Interrupts are off, so count reads of port 0x80 (about 1 microsecond each). */
static void delay_ms(int ms)
{
	int i;
	for (i = ms * 1000; i > 0; i--)
		asm volatile ("inb $0x80,%%al":::"eax");
}

static u4_t get4(unsigned char *p)
{
	return *(u4_t *) p;
}

/* The port of a register: the extended address (ACPI 2.0) or the old field. */
static u4_t fadt_port(unsigned char *fadt, u4_t length, int old, int ext)
{
	if (length >= ext + 12 && fadt[ext] == 1 && get4(fadt + ext + 4) != 0)
		return get4(fadt + ext + 4) & 0xffff;
	return get4(fadt + old) & 0xffff;
}

/* Read a small constant at *p and move *p behind it. Returns -1 for anything else. */
static int aml_constant(unsigned char **p, unsigned char *end)
{
	int v;
	if (*p + 3 > end)
		return -1;
	switch (**p) {
	case 0x00:		/* ZeroOp */
	case 0x01:		/* OneOp */
		v = **p;
		*p += 1;
		return v;
	case 0x0a:		/* BytePrefix */
		v = (*p)[1];
		*p += 2;
		return v;
	case 0x0b:		/* WordPrefix */
		v = (*p)[1];
		*p += 3;
		return v;
	}
	return -1;
}

/* Name (_S5, Package () {SLP_TYPa, SLP_TYPb, ...}) */
static int find_s5(unsigned char *dsdt)
{
	unsigned char *end, *p, *q;
	int a, b;

	if (dsdt == NULL || strncmp((char *) dsdt, "DSDT", 4) != 0)
		return 0;
	end = dsdt + get4(dsdt + 4);
	for (p = dsdt + 38; p + 12 < end; p++) {
		if (p[0] != '_' || p[1] != 'S' || p[2] != '5' || p[3] != '_')
			continue;
		if (p[-1] != 0x08 && !(p[-1] == '\\' && p[-2] == 0x08))
			continue;	/* not a NameOp */
		if (p[4] != 0x12)
			continue;	/* not a package */
		q = p + 5;
		q += (*q >> 6) + 1;	/* the length of the package */
		q++;		/* the number of elements */
		a = aml_constant(&q, end);
		b = aml_constant(&q, end);
		if (a < 0)
			continue;
		s5_typ_a = a & 7;
		s5_typ_b = (b < 0 ? a : b) & 7;
		return 1;
	}
	return 0;
}

void acpi_init(void)
{
	unsigned char *fadt = acpi_find_table("FACP");
	unsigned char *dsdt;
	u4_t length;

	if (fadt == NULL) {
		printf("ACPI: no FADT, the computer cannot switch itself off.\n");
		return;
	}
	length = get4(fadt + 4);
	dsdt = (unsigned char *) get4(fadt + FADT_DSDT);
	if (length >= FADT_X_DSDT + 8 && get4(fadt + FADT_X_DSDT) != 0 && get4(fadt + FADT_X_DSDT + 4) == 0)
		dsdt = (unsigned char *) get4(fadt + FADT_X_DSDT);
	if (!find_s5(dsdt)) {
		printf("ACPI: no _S5 package, the computer cannot switch itself off.\n");
		return;
	}
	smi_cmd = get4(fadt + FADT_SMI_CMD) & 0xffff;
	acpi_enable = fadt[FADT_ACPI_ENABLE];
	pm1b_cnt = fadt_port(fadt, length, FADT_PM1B_CNT, FADT_X_PM1B_CNT);
	pm1a_cnt = fadt_port(fadt, length, FADT_PM1A_CNT, FADT_X_PM1A_CNT);
	printf("ACPI: power off with PM1a 0x%lx, PM1b 0x%lx, S5 type %d/%d.\n", pm1a_cnt, pm1b_cnt, s5_typ_a, s5_typ_b);
}

void acpi_power_off(void)
{
	int i;

	asm volatile ("cli");
	if (pm1a_cnt != 0) {
		printf("Switching off.\n");
		if (!(pm_in(pm1a_cnt) & SCI_EN) && smi_cmd != 0 && acpi_enable != 0) {
			/* The registers work only in ACPI mode; the firmware changes to it. */
			asm volatile ("outb %b0,%w1"::"a" (acpi_enable), "Nd"(smi_cmd));
			for (i = 0; i < 3000 && !(pm_in(pm1a_cnt) & SCI_EN); i++)
				delay_ms(1);
		}
		asm volatile ("wbinvd");
		pm_out(pm1a_cnt, (pm_in(pm1a_cnt) & ~SLP_MASK) | (s5_typ_a << SLP_TYP_SHIFT) | SLP_EN);
		if (pm1b_cnt != 0)
			pm_out(pm1b_cnt, (pm_in(pm1b_cnt) & ~SLP_MASK) | (s5_typ_b << SLP_TYP_SHIFT) | SLP_EN);
		delay_ms(3000);
	}
	vga_console_restore();
	printf("It is now safe to switch off the computer.\n");
	halt_forever();
}
