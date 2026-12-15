#ifndef DSS_H
#define DSS_H

#include <stdint.h>

/* 640x480 @ 60 Hz (CEA VIC 1), both syncs active low */
#define FB_WIDTH    640
#define FB_HEIGHT   480
#define HFP         16
#define HSW         96
#define HBP         48
#define VFP         10
#define VSW         2
#define VBP         33

/* XRGB8888 framebuffer, just above the kernel's link region (linker-jcore.ld) */
#define FB_ADDR     0x84000000
#define FB_SIZE     (FB_WIDTH * FB_HEIGHT * 4)

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* Replace bits hi..lo of a register */
static inline void reg_field(uint32_t addr, uint32_t val, int hi, int lo)
{
    uint32_t mask = (0xFFFFFFFFu >> (31 - (hi - lo))) << lo;
    REG32(addr) = (REG32(addr) & ~mask) | ((val << lo) & mask);
}

/* Poll until (reg & mask) == val. Returns 0, or -1 on timeout. */
int reg_wait(uint32_t addr, uint32_t mask, uint32_t val);

int dss_power_on(void);
void dispc_init(uint32_t fb);
void dispc_enable(void);
void dispc_report(void);

#endif
