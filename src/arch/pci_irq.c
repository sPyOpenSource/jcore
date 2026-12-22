/*
 * Fill in the PCI interrupt line of devices the firmware left unassigned.
 *
 * A BIOS writes the legacy IRQ of every PCI device into its Interrupt Line
 * register (config 0x3C).  OVMF (UEFI) leaves it at 0xFF for some devices,
 * although it does program the interrupt routing of the PIIX south bridge.
 * Drivers read the Interrupt Line, so on UEFI those devices get no
 * interrupts.  This fills in the missing lines from the PIIX routing before
 * any driver runs.
 *
 * On QEMU's i440FX/PIIX machine ("pc"), INTx pin P (1..4) of the device in
 * slot S on bus 0 is wired to PIRQ (S - 1 + P - 1) mod 4, and the PIRQ Route
 * Control registers (PIIX function 0, config 0x60..0x63) hold the IRQ of each
 * PIRQ (bit 7 set: not routed).
 */

#include "all.h"

#define PCI_CONFIG_ADDRESS	0xCF8
#define PCI_CONFIG_DATA		0xCFC

#define PCI_VENDOR_INTEL	0x8086
#define PIIX_ROUTE_BASE		0x60	/* PIRQA..PIRQD Route Control */
#define PIIX_ROUTE_DISABLED	0x80

static inline void pci_outl(unsigned short port, u4_t val)
{
	asm volatile ("outl %0,%1"::"a" (val), "d"(port));
}

static inline u4_t pci_inl(unsigned short port)
{
	u4_t ret;
	asm volatile ("inl %1,%0":"=a" (ret):"d"(port));
	return ret;
}

static u4_t pci_read32(int bus, int dev, int fn, int reg)
{
	pci_outl(PCI_CONFIG_ADDRESS, 0x80000000 | (bus << 16) | (dev << 11) | (fn << 8) | (reg & 0xFC));
	return pci_inl(PCI_CONFIG_DATA);
}

/* For the kernel only: the Java drivers use the same ports without a lock. */
u4_t pci_config_read32(int bus, int dev, int fn, int reg)
{
	/* jx.devices.pci.PCIGod only finds the bus if the address port is as it was at the start */
	u4_t old = pci_inl(PCI_CONFIG_ADDRESS);
	u4_t value = pci_read32(bus, dev, fn, reg);
	pci_outl(PCI_CONFIG_ADDRESS, old);
	return value;
}

static void pci_write8(int bus, int dev, int fn, int reg, u1_t val)
{
	u4_t old;
	int shift = (reg & 3) * 8;

	old = pci_read32(bus, dev, fn, reg);
	old = (old & ~(0xFFu << shift)) | ((u4_t) val << shift);
	pci_outl(PCI_CONFIG_ADDRESS, 0x80000000 | (bus << 16) | (dev << 11) | (fn << 8) | (reg & 0xFC));
	pci_outl(PCI_CONFIG_DATA, old);
}

/* Is the south bridge at 00:01.0 a PIIX3 or PIIX4 ISA bridge? */
static int piix_present(void)
{
	u4_t id = pci_read32(0, 1, 0, 0x00);
	u4_t device = id >> 16;

	if ((id & 0xFFFF) != PCI_VENDOR_INTEL)
		return 0;
	return device == 0x7000 || device == 0x7110 || device == 0x122E;
}

void pci_fixup_irq_lines(void)
{
	u4_t routes;
	int dev, fn, nfn, fixed = 0;

	if (!piix_present())
		return;
	routes = pci_read32(0, 1, 0, PIIX_ROUTE_BASE);

	for (dev = 0; dev < 32; dev++) {
		nfn = 1;
		for (fn = 0; fn < nfn; fn++) {
			u4_t id = pci_read32(0, dev, fn, 0x00);
			u4_t intr;
			int pin, line, pirq, route;

			if ((id & 0xFFFF) == 0xFFFF)
				continue;
			if (fn == 0 && (pci_read32(0, dev, 0, 0x0C) & 0x00800000))
				nfn = 8;	/* multi-function device */

			intr = pci_read32(0, dev, fn, 0x3C);
			line = intr & 0xFF;
			pin = (intr >> 8) & 0xFF;
			if (pin < 1 || pin > 4 || (line != 0xFF && line != 0))
				continue;

			pirq = (dev - 1 + pin - 1) & 3;
			route = (routes >> (pirq * 8)) & 0xFF;
			if (route & PIIX_ROUTE_DISABLED)
				continue;
			pci_write8(0, dev, fn, 0x3C, route & 0x0F);
			printf("PCI %02x.%d: interrupt line was unset, now IRQ %d (PIRQ%c)\n", dev, fn, route & 0x0F, 'A' + pirq);
			fixed++;
		}
	}
	if (fixed)
		printf("PCI: filled in %d interrupt line(s) from the PIIX routing\n", fixed);
}
