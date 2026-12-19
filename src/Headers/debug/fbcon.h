#ifndef __FBCON_H
#define __FBCON_H

int fbcon_init(void);
void fbcon_show(void);
void fbcon_hide(void);
void fbcon_putc(int ch);

#endif				/* __FBCON_H */
