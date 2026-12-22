#ifndef __SERIALDBG_H
#define __SERIALDBG_H
extern int debug_port;

void ser_putc(int x, char c);
void dbg_print(int port, char *s);
void vga_console_init(void);
void vga_console_disable(void);
void vga_console_framebuffer(u4_t base, int width, int height, int pitch, int bitsPerPixel);
void vga_console_restore(void);
int serial_present(void);
void check_serial();
void ser_dump(int port, const char *ptr, unsigned int size);
int ser_trygetchar(int port);
#ifdef LOG_PRINTF
void init_log_space();
void mem_putc(int x, char c);
#endif

#ifdef KERNEL
#define DUMP(ptr, l) ser_dump(debug_port, ptr, l)
#else
#define DUMP(ptr, l) pty_dump(ptr, l)
#endif

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
void init_serial(int port);
int read_line(int port, char *msg, int msg_size);
void ser_enable_break(void);
void ser_getdata(int port, char *ptr, u4_t size);
void ser_putchar(int port, int ch);
/* a line drawn again in place, such as a progress bar (see serialdbg.c) */
void progress_begin(void);
void progress_end(void);
void progress_close(void);
u4_t bootlog_start(void);
u4_t bootlog_end(void);
int bootlog_at(u4_t pos);
#endif

#endif				/* __SERIALDBG_H */
