#include "llama2.h"
#include "includes/led_debug.h"

extern void ser_dump(int port, const char *ptr, unsigned int size);

/* Serial port and screen */
static void uart_putc(char c) {
    ser_dump(0, &c, 1);
}

static void uart_puts(const char *s) {
    while (*s) {
        if (*s == '\n') uart_putc('\r');
        uart_putc(*s++);
    }
}

extern const char _binary_model_bin_start[];

void llm_from_data(const char *model_data) {
    uart_puts("loading model... ");
    Transformer t;
    int rc = build_transformer(&t, model_data);
    if (rc != 0) {
        uart_puts("FAIL\n");
#ifndef QEMU
        led_signal(3);
#endif
        return;
    }
    uart_puts("OK\ngenerating...\n");

    generate(&t, 256, uart_putc);

    uart_puts("\ndone\n");
}

void llm(void) {
    uart_puts("JX boot: OK\n");

    llm_from_data(_binary_model_bin_start);

#ifndef QEMU
    led_signal(1);
#endif
}
