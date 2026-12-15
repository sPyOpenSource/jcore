#ifndef CONSOLE_H
#define CONSOLE_H

/* Text console on a 32-bit XRGB framebuffer. Everything written to the serial
   port also goes to console_putc(); output from before console_init() is kept
   and shown once the screen is up. */
void console_init(void *framebuffer, int width, int height);
void console_putc(char c);

#endif
