#ifndef HDMI_H
#define HDMI_H

/* Bring up HDMI at 640x480@60 showing the framebuffer at FB_ADDR.
   Returns 0, or -1 if the hardware did not respond. Never hangs. */
int hdmi_init(void);

#endif
