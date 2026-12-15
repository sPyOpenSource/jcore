/* AM5729 HDMI transmitter: wrapper (WP), PLL, PHY and core.
   Video is sent in DVI mode: no audio and no infoframes are needed. */
#include "dss.h"
#include "hdmi.h"
#include "misc.h"

#define CM_SYS_CLKSEL           0x4AE06110

#define WP_BASE                 0x58040000
#define WP_SYSCONFIG            (WP_BASE + 0x10)
#define WP_IRQSTATUS_RAW        (WP_BASE + 0x24)
#define WP_IRQSTATUS            (WP_BASE + 0x28)
#define WP_IRQENABLE_CLR        (WP_BASE + 0x30)
#define WP_PWR_CTRL             (WP_BASE + 0x40)
#define WP_VIDEO_CFG            (WP_BASE + 0x50)
#define WP_VIDEO_SIZE           (WP_BASE + 0x60)
#define WP_VIDEO_TIMING_H       (WP_BASE + 0x68)
#define WP_VIDEO_TIMING_V       (WP_BASE + 0x6C)

#define IRQ_LINK_CONNECT        (1U << 25)

/* WP_PWR_CTRL commands */
#define PLL_PWR_ALL_ON          2
#define PHY_PWR_LDO_ON          1
#define PHY_PWR_TX_ON           2

#define PLL_BASE                0x58040200
#define PLL_STATUS              (PLL_BASE + 0x04)
#define PLL_GO                  (PLL_BASE + 0x08)
#define PLL_CFG1                (PLL_BASE + 0x0C)
#define PLL_CFG2                (PLL_BASE + 0x10)
#define PLL_CFG3                (PLL_BASE + 0x14)
#define PLL_CFG4                (PLL_BASE + 0x20)

/* Bit clock = 10 * 25.175 MHz = 251.75 MHz from the board's 20 MHz crystal:
   20 MHz / N * (M + F/2^18) = 755.25 MHz, / M2 = 251.75 MHz */
#define PLL_N                   8
#define PLL_M                   302
#define PLL_F                   26214
#define PLL_M2                  3
#define PLL_SD                  4       /* ceil(755 / 250) */

#define PHY_BASE                0x58040300
#define PHY_TX_CTRL             (PHY_BASE + 0x00)
#define PHY_DIGITAL_CTRL        (PHY_BASE + 0x04)
#define PHY_PAD_CFG_CTRL        (PHY_BASE + 0x0C)
#define PHY_BIST_CONTROL        (PHY_BASE + 0x1C)

/* Core registers are 8 bits wide, one per word */
#define CORE_BASE               0x58060000
#define CORE_IH_MUTE            0x007FC
#define CORE_TX_INVID0          0x00800
#define CORE_VP_PR_CD           0x02004
#define CORE_VP_STUFF           0x02008
#define CORE_VP_CONF            0x02010
#define CORE_FC_INVIDCONF       0x04000
#define CORE_FC_INHACTIV0       0x04004
#define CORE_FC_INHACTIV1       0x04008
#define CORE_FC_INHBLANK0       0x0400C
#define CORE_FC_INHBLANK1       0x04010
#define CORE_FC_INVACTIV0       0x04014
#define CORE_FC_INVACTIV1       0x04018
#define CORE_FC_INVBLANK        0x0401C
#define CORE_FC_HSYNCINDELAY0   0x04020
#define CORE_FC_HSYNCINDELAY1   0x04024
#define CORE_FC_HSYNCINWIDTH0   0x04028
#define CORE_FC_HSYNCINWIDTH1   0x0402C
#define CORE_FC_VSYNCINDELAY    0x04030
#define CORE_FC_VSYNCINWIDTH    0x04034
#define CORE_FC_CTRLDUR         0x04044
#define CORE_FC_EXCTRLDUR       0x04048
#define CORE_FC_EXCTRLSPAC      0x0404C
#define CORE_FC_CH0PREAM        0x04050
#define CORE_FC_CH1PREAM        0x04054
#define CORE_FC_CH2PREAM        0x04058
#define CORE_FC_PRCONF          0x04380
#define CORE_MC_CLKDIS          0x10004
#define CORE_MC_FLOWCTRL        0x10010

static void core_field(uint32_t reg, uint32_t val, int hi, int lo)
{
    reg_field(CORE_BASE + reg, val, hi, lo);
}

static int pll_start(void)
{
    /* CM_SYS_CLKSEL: 2 = 20 MHz, what the BeagleBone AI has */
    if ((REG32(CM_SYS_CLKSEL) & 7) != 2) {
        dprintf("HDMI: unexpected crystal (CM_SYS_CLKSEL=0x%x)\n",
                REG32(CM_SYS_CLKSEL));
        return -1;
    }

    reg_field(WP_PWR_CTRL, PLL_PWR_ALL_ON, 3, 2);
    if (reg_wait(WP_PWR_CTRL, 3, PLL_PWR_ALL_ON)) {
        dprintf("HDMI: PLL did not power up\n");
        return -1;
    }

    REG32(PLL_CFG1) = (PLL_M << 9) | ((PLL_N - 1) << 1);
    reg_field(PLL_CFG2, 0, 12, 12);
    reg_field(PLL_CFG2, 1, 13, 13);         /* reference clock enable */
    reg_field(PLL_CFG2, 0, 14, 14);
    reg_field(PLL_CFG2, 3, 22, 21);         /* reference = SYSCLK */
    reg_field(PLL_CFG2, 2, 3, 1);           /* DCO range below 1.5 GHz */
    reg_field(PLL_CFG3, PLL_SD, 17, 10);
    reg_field(PLL_CFG4, PLL_M2, 24, 18);
    reg_field(PLL_CFG4, PLL_F, 17, 0);

    REG32(PLL_GO) = 1;
    if (reg_wait(PLL_GO, 1, 0) || reg_wait(PLL_STATUS, 2, 2)) {
        dprintf("HDMI: PLL did not lock (STATUS=0x%x)\n", REG32(PLL_STATUS));
        return -1;
    }
    return 0;
}

static int phy_power(uint32_t state)
{
    reg_field(WP_PWR_CTRL, state, 7, 6);
    return reg_wait(WP_PWR_CTRL, 3U << 4, state << 4);
}

static int phy_start(void)
{
    (void)REG32(PHY_TX_CTRL);               /* first access wakes the PHY */
    reg_field(PHY_BIST_CONTROL, 1, 11, 11);
    reg_field(PHY_TX_CTRL, 0, 31, 30);      /* DCO clock differs from bit clock */
    REG32(PHY_DIGITAL_CTRL) = 0xF0000000;
    reg_field(PHY_PAD_CFG_CTRL, 0, 30, 22); /* straight lane order and polarity */

    if (phy_power(PHY_PWR_LDO_ON)) {
        dprintf("HDMI: PHY did not power up\n");
        return -1;
    }
    return 0;
}

static void wp_config(void)
{
    REG32(WP_VIDEO_TIMING_H) = (HBP << 20) | (HFP << 8) | (HSW - 1);
    REG32(WP_VIDEO_TIMING_V) = (VBP << 20) | (VFP << 8) | VSW;
    REG32(WP_VIDEO_SIZE) = (FB_HEIGHT << 16) | FB_WIDTH;

    reg_field(WP_VIDEO_CFG, 1, 10, 8);      /* 24-bit RGB */
    reg_field(WP_VIDEO_CFG, 3, 7, 6);       /* syncs from DISPC active high */
    reg_field(WP_VIDEO_CFG, 3, 5, 4);       /* invert: mode wants active low */
    reg_field(WP_VIDEO_CFG, 0, 3, 3);       /* progressive */
    reg_field(WP_VIDEO_CFG, 3, 1, 0);       /* WP is the timing master */
}

static void core_config(void)
{
    const uint32_t hblank = HFP + HSW + HBP;
    const uint32_t vblank = VFP + VSW + VBP;

    core_field(CORE_IH_MUTE, 3, 1, 0);      /* polled: no interrupts */

    /* Frame composer. Syncs active low, DE active high, DVI, progressive */
    core_field(CORE_FC_INVIDCONF, 0, 6, 5);
    core_field(CORE_FC_INVIDCONF, 1, 4, 4);
    core_field(CORE_FC_INVIDCONF, 0, 3, 3);
    core_field(CORE_FC_INVIDCONF, 0, 1, 0);

    core_field(CORE_FC_INHACTIV1, FB_WIDTH >> 8, 4, 0);
    core_field(CORE_FC_INHACTIV0, FB_WIDTH & 0xFF, 7, 0);
    core_field(CORE_FC_INVACTIV1, FB_HEIGHT >> 8, 4, 0);
    core_field(CORE_FC_INVACTIV0, FB_HEIGHT & 0xFF, 7, 0);
    core_field(CORE_FC_INHBLANK1, hblank >> 8, 4, 0);
    core_field(CORE_FC_INHBLANK0, hblank & 0xFF, 7, 0);
    core_field(CORE_FC_INVBLANK, vblank, 7, 0);
    core_field(CORE_FC_HSYNCINDELAY1, HFP >> 8, 4, 0);
    core_field(CORE_FC_HSYNCINDELAY0, HFP & 0xFF, 7, 0);
    core_field(CORE_FC_VSYNCINDELAY, VFP, 7, 0);
    core_field(CORE_FC_HSYNCINWIDTH1, HSW >> 8, 1, 0);
    core_field(CORE_FC_HSYNCINWIDTH0, HSW & 0xFF, 7, 0);
    core_field(CORE_FC_VSYNCINWIDTH, VSW, 5, 0);
    core_field(CORE_FC_PRCONF, 1, 7, 4);    /* no pixel repetition */

    /* Video packetizer: 24-bit, bypassed */
    core_field(CORE_VP_PR_CD, 0, 7, 4);
    core_field(CORE_VP_CONF, 1, 6, 6);
    core_field(CORE_VP_CONF, 0, 5, 5);
    core_field(CORE_VP_CONF, 0, 3, 3);
    core_field(CORE_VP_STUFF, 2, 2, 1);
    core_field(CORE_VP_CONF, 2, 1, 0);

    core_field(CORE_TX_INVID0, 1, 4, 0);    /* sampler: RGB 4:4:4, 8 bpc */
    core_field(CORE_MC_FLOWCTRL, 0, 0, 0);  /* RGB in, RGB out: no conversion */

    core_field(CORE_FC_CTRLDUR, 0x0C, 7, 0);
    core_field(CORE_FC_EXCTRLDUR, 0x20, 7, 0);
    core_field(CORE_FC_EXCTRLSPAC, 0x01, 7, 0);
    core_field(CORE_FC_CH0PREAM, 0x0B, 7, 0);
    core_field(CORE_FC_CH1PREAM, 0x16, 5, 0);
    core_field(CORE_FC_CH2PREAM, 0x21, 5, 0);
    core_field(CORE_MC_CLKDIS, 0, 1, 0);    /* pixel and TMDS clocks on */
}

int hdmi_init(void)
{
    if (dss_power_on())
        return -1;

    reg_field(WP_SYSCONFIG, 1, 3, 2);       /* no idle */
    REG32(WP_IRQENABLE_CLR) = 0xFFFFFFFF;
    REG32(WP_IRQSTATUS) = 0xFFFFFFFF;

    if (pll_start() || phy_start())
        return -1;

    wp_config();
    core_config();
    dispc_init(FB_ADDR);
    dispc_enable();
    reg_field(WP_VIDEO_CFG, 1, 31, 31);     /* start video */

    if (!(REG32(WP_IRQSTATUS_RAW) & IRQ_LINK_CONNECT))
        dprintf("HDMI: no monitor detected, sending video anyway\n");
    if (phy_power(PHY_PWR_TX_ON)) {
        dprintf("HDMI: transmitter did not turn on\n");
        return -1;
    }

    dprintf("HDMI: %dx%d on\n", FB_WIDTH, FB_HEIGHT);
    dispc_report();
    return 0;
}
