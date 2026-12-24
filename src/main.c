#include "all.h"
/* The MMC2 driver is not usable on the BeagleBone AI yet: its PRCM, pad and MMC
   addresses are not the AM5729's (the SD slot is MMC1 at 0x4809C000) and it
   polls without timeouts. Define this only while working on it. */
#ifdef BBAI_EXPERIMENTAL_DRIVERS
#include "drivers/prcm.h"
#include "drivers/pinmux.h"
#include "drivers/mmc2.h"
#endif
#ifndef QEMU
#include "drivers/dss.h"
#include "drivers/hdmi.h"
#endif

#include "console.h"
#include "led_debug.h"
#include "fs/vfs.h"
#include "fs/fat32.h"
#include "drivers/ram_blk.h"
#include "run_model.h"

struct multiboot_info boot_info;

extern void init_serial(int port);
extern void gic_init(void);
extern void arch_timer_init(void);
extern void irq_enable(void);

extern void llm_from_data(const char *model_data);
#ifdef QEMU
extern void loader_load_jlls(void);
#endif
extern const char _binary_model_bin_start[];

/* RunModel weights (safetensors file) linked into the kernel image. */
extern char _binary_model_safetensors_start[];
extern char _binary_model_safetensors_end[];

static void worker_thread(void *param)
{
    int i;
    (void)param;

    for (i = 0; i < 5; i++) {
        dprintf("worker: hello from jcore thread! (iteration %d)\n", i);
        {
            volatile int j;
            for (j = 0; j < 1000000; j++);
        }
        threadyield();
    }

    dprintf("worker: done, exiting\n");
    thread_exit();
}

static char model_buffer[2 * 1024 * 1024];

extern struct vfs_ops fat32_vfs_ops;

static void vfs_llm_thread(void *param)
{
    (void)param;
#ifndef QEMU
    /* No RAM disk on the board; use the model linked into the kernel */
    llm_from_data(_binary_model_bin_start);
#else
    struct mmc_block_dev ram_dev;

    ram_blk_init_at(&ram_dev, 66000, (void *)0x45000000);
    vfs_init();

    if (vfs_mount("/sd", &fat32_vfs_ops, &ram_dev) != 0)
        dprintf("VFS: mount FAIL\n");
    else {
        int fd = vfs_open("/sd/MODEL.BIN", 0);
        if (fd < 0)
            dprintf("VFS: open FAIL\n");
        else {
            int n = vfs_read(fd, model_buffer, sizeof(model_buffer));
            vfs_close(fd);
            if (n > 0)
                llm_from_data(model_buffer);
        }
    }
#endif

    thread_exit();
}

static void run_model_thread(void *param)
{
    (void)param;
    unsigned long model_len = (unsigned long)(
        _binary_model_safetensors_end - _binary_model_safetensors_start);
    dprintf("run_model: model.safetensors %d bytes\n", (int)model_len);
    run_model_default_prompt(_binary_model_safetensors_start, model_len);
    thread_exit();
}

void start_domain_zero(void *dummy)
{
    ThreadDesc *t;
    (void)dummy;

    dprintf("domain zero started\n");

    t = createThread(domainZero, worker_thread, (void *)0x1234, STATE_RUNNABLE, SCHED_CREATETHREAD_DEFAULT);
    setThreadName(t, "Worker", NULL);

    //t = createThread(domainZero, vfs_llm_thread, (void *)0, STATE_RUNNABLE, SCHED_CREATETHREAD_DEFAULT);
    //setThreadName(t, "VFS_LLM", NULL);

    t = createThread(domainZero, run_model_thread, (void *)0, STATE_RUNNABLE, SCHED_CREATETHREAD_DEFAULT);
    setThreadName(t, "RUN_MODEL", NULL);

    thread_exit();
}

void main(void)
{
    ThreadDesc *initial;

    init_serial(0);

    dprintf("\n=== jcore RTOS on ARM ===\n");
    dprintf("init serial: OK\n");

#ifndef QEMU
    led_on();
    if (hdmi_init() == 0)
        console_init((void *)FB_ADDR, FB_WIDTH, FB_HEIGHT);
    else
        dprintf("HDMI: off, serial output only\n");
#endif

#ifdef BBAI_EXPERIMENTAL_DRIVERS
    prcm_enable_mmc2();
    pinmux_init_mmc2();
    dprintf("MMC2: %s\n", mmc2_init() == 0 ? "SD card initialized" : "SD card init failed");
#endif

    gic_init();
    dprintf("init GIC: OK\n");
    
    init_domainsys();
    dprintf("init domains: OK\n");
    
    threads_init();
    dprintf("init threads: OK\n");

#ifdef QEMU
    loader_load_jlls();
#endif

    arch_timer_init();
    dprintf("init timer: OK\n");

    irq_enable();
    dprintf("IRQs enabled\n");

    initial = createThread(domainZero, start_domain_zero, (void *)0, STATE_RUNNABLE, SCHED_CREATETHREAD_DEFAULT);
    setThreadName(initial, "DomainZero:InitialThread", NULL);

    dprintf("starting scheduler...\n");
    thread_exit();

    for (;;);
}
