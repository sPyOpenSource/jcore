/* AM5729 display subsystem: power, clocks, and the display controller (DISPC)
   feeding the framebuffer to the TV output, which is wired to HDMI. */
#include "dss.h"
#include "misc.h"

/* PRCM */
#define PM_DSS_PWRSTCTRL        0x4AE07100
#define PM_DSS_PWRSTST          0x4AE07104
#define CM_DSS_CLKSTCTRL        0x4A009100
#define CM_DSS_DSS_CLKCTRL      0x4A009120
#define CLKCTRL_OPT_CLKS        ((1U << 8) | (1U << 9) | (1U << 10) | (1U << 11))
                                /* DSS, 48 MHz, HDMI PLL reference, 32 kHz */

/* Control module */
#define CTRL_CORE_DSS_PLL_CONTROL 0x4A002538
#define CTRL_CORE_DESHDCP_CLK     0x4A002558

#define DSS_BASE                0x58000000
#define DSS_SYSSTATUS           (DSS_BASE + 0x14)
#define DSS_CONTROL             (DSS_BASE + 0x40)

#define DISPC_BASE              0x58001000
#define DISPC_SYSCONFIG         (DISPC_BASE + 0x010)
#define DISPC_IRQSTATUS         (DISPC_BASE + 0x018)
#define DISPC_IRQENABLE         (DISPC_BASE + 0x01C)
#define DISPC_CONTROL           (DISPC_BASE + 0x040)
#define DISPC_CONFIG            (DISPC_BASE + 0x044)
#define DISPC_DEFAULT_COLOR_TV  (DISPC_BASE + 0x050)
#define DISPC_GLOBAL_ALPHA      (DISPC_BASE + 0x074)
#define DISPC_SIZE_TV           (DISPC_BASE + 0x078)
#define DISPC_GFX_BA0           (DISPC_BASE + 0x080)
#define DISPC_GFX_BA1           (DISPC_BASE + 0x084)
#define DISPC_GFX_POSITION      (DISPC_BASE + 0x088)
#define DISPC_GFX_SIZE          (DISPC_BASE + 0x08C)
#define DISPC_GFX_ATTRIBUTES    (DISPC_BASE + 0x0A0)
#define DISPC_GFX_FIFO_THRESH   (DISPC_BASE + 0x0A4)
#define DISPC_GFX_FIFO_SIZE     (DISPC_BASE + 0x0A8)
#define DISPC_GFX_ROW_INC       (DISPC_BASE + 0x0AC)
#define DISPC_GFX_PIXEL_INC     (DISPC_BASE + 0x0B0)
#define DISPC_GFX_PRELOAD       (DISPC_BASE + 0x22C)
#define DISPC_DIVISOR           (DISPC_BASE + 0x804)
#define DISPC_MSTANDBY_CTRL     (DISPC_BASE + 0x858)

#define CONTROL_TV_ENABLE       (1U << 1)
#define CONTROL_TV_GO           (1U << 6)

#define IRQ_TV_VSYNC            ((1U << 2) | (1U << 3))
#define IRQ_GFX_UNDERFLOW       (1U << 6)
#define IRQ_OCP_ERR             (1U << 9)
#define IRQ_TV_SYNC_LOST        (1U << 15)

__attribute__((noinline))
int reg_wait(uint32_t addr, uint32_t mask, uint32_t val)
{
    for (int i = 0; i < 1000000; i++)
        if ((REG32(addr) & mask) == val)
            return 0;
    return -1;
}

int dss_power_on(void)
{
    /* Without this clock the subsystem never leaves reset */
    reg_field(CTRL_CORE_DESHDCP_CLK, 1, 0, 0);

    reg_field(PM_DSS_PWRSTCTRL, 3, 1, 0);           /* power domain on */
    reg_field(CM_DSS_CLKSTCTRL, 2, 1, 0);           /* software wake-up */
    REG32(CM_DSS_DSS_CLKCTRL) |= CLKCTRL_OPT_CLKS;
    reg_field(CM_DSS_DSS_CLKCTRL, 2, 1, 0);         /* module enabled */

    if (reg_wait(PM_DSS_PWRSTST, 3, 3)) {
        dprintf("DSS: power domain did not turn on\n");
        return -1;
    }
    /* Never touch DSS registers unless this succeeds: it would bus-fault */
    if (reg_wait(CM_DSS_DSS_CLKCTRL, 3U << 16, 0)) {
        dprintf("DSS: module clock did not start (CLKCTRL=0x%x)\n",
                REG32(CM_DSS_DSS_CLKCTRL));
        return -1;
    }
    if (reg_wait(DSS_SYSSTATUS, 1, 1)) {
        dprintf("DSS: reset did not complete\n");
        return -1;
    }

    reg_field(DSS_CONTROL, 0, 0, 0);                /* clocks from PRCM */
    reg_field(DSS_CONTROL, 0, 9, 7);
    reg_field(CTRL_CORE_DSS_PLL_CONTROL, 0, 2, 2);  /* ungate the HDMI PLL */
    return 0;
}

void dispc_init(uint32_t fb)
{
    uint32_t fifo;

    REG32(DISPC_SYSCONFIG) = (1U << 12) | (1U << 3);    /* no standby, no idle */
    reg_field(DISPC_MSTANDBY_CTRL, 1, 0, 0);
    REG32(DISPC_IRQENABLE) = 0;

    REG32(DISPC_DIVISOR) = (1U << 16) | 1;              /* core clock = DSS clock */
    reg_field(DISPC_CONFIG, 2, 2, 1);                   /* frame data only, no palette */
    REG32(DISPC_DEFAULT_COLOR_TV) = 0;
    REG32(DISPC_GLOBAL_ALPHA) = 0xFFFFFFFF;

    REG32(DISPC_SIZE_TV) = ((FB_HEIGHT - 1) << 16) | (FB_WIDTH - 1);

    REG32(DISPC_GFX_BA0) = fb;
    REG32(DISPC_GFX_BA1) = fb;
    REG32(DISPC_GFX_POSITION) = 0;
    REG32(DISPC_GFX_SIZE) = ((FB_HEIGHT - 1) << 16) | (FB_WIDTH - 1);
    REG32(DISPC_GFX_ROW_INC) = 1;                       /* 1 = contiguous */
    REG32(DISPC_GFX_PIXEL_INC) = 1;

    /* Refill as soon as one 8x128-bit burst fits. Units are 16 bytes. */
    fifo = REG32(DISPC_GFX_FIFO_SIZE) & 0xFFFF;
    if (fifo > 8) {
        REG32(DISPC_GFX_FIFO_THRESH) = ((fifo - 1) << 16) | (fifo - 8);
        REG32(DISPC_GFX_PRELOAD) = fifo - 1 < 0xFFF ? fifo - 1 : 0xFFF;
    }

    REG32(DISPC_GFX_ATTRIBUTES) =
        (1U << 25) |        /* z-order enable */
        (1U << 8) |         /* to TV output */
        (2U << 6) |         /* 8x128-bit bursts */
        (8U << 1) |         /* XRGB8888 */
        (1U << 0);          /* enable */
}

void dispc_enable(void)
{
    REG32(DISPC_IRQSTATUS) = 0xFFFFFFFF;
    REG32(DISPC_CONTROL) |= CONTROL_TV_ENABLE;
    REG32(DISPC_CONTROL) |= CONTROL_TV_GO;
}

/* Say whether frames are really going out */
void dispc_report(void)
{
    uint32_t st;

    REG32(DISPC_IRQSTATUS) = 0xFFFFFFFF;
    for (int i = 0; i < 1000000; i++)
        if (REG32(DISPC_IRQSTATUS) & IRQ_TV_VSYNC)
            break;
    st = REG32(DISPC_IRQSTATUS);
    dprintf("DISPC: %s%s%s%s (IRQSTATUS=0x%x)\n",
            (st & IRQ_TV_VSYNC) ? "frames running" : "NO VSYNC",
            (st & IRQ_GFX_UNDERFLOW) ? ", FIFO underflow" : "",
            (st & IRQ_OCP_ERR) ? ", bus error" : "",
            (st & IRQ_TV_SYNC_LOST) ? ", sync lost" : "", st);
}
