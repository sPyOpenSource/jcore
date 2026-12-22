#ifndef __FBCON_H
#define __FBCON_H

int fbcon_init(void);
void fbcon_show(void);
void fbcon_hide(void);
void fbcon_putc(int ch);
void fbcon_set_mode(u4_t base, int width, int height, int pitch, int bitsPerPixel);

#endif				/* __FBCON_H */
