/* sr_put.h: Cover Flow's band (2.3 MB a frame) to the X server through shared memory. Measured in the emulator (2026-12-23): 6 ms, through the
 * socket 13 ms, the covers in it 9 ms. The copy from the SDK's pixmap to the window takes 70 ms there, but that is QEMU's VESA screen
 * memory; the car has its own graphics driver, and its time is in the app's log ("cover flow: ..."). */
#ifndef SR_PUT_H
#define SR_PUT_H
#include <cairo/cairo.h>

/* An image surface (RGB24, w x h) for sr_put_show. Shared with the server of cr's target if that works, otherwise a plain one. */
cairo_surface_t *sr_put_new(cairo_t *cr, int w, int h);
/* Rows y0..y0+n of the picture to (0, y + y0) of cr's target. */
void sr_put_show(cairo_t *cr, cairo_surface_t *s, int y, int y0, int n);
int  sr_put_shared(void);
void sr_put_wait(void);              /* until the server has done what was asked of it before (for the timing) */
void sr_put_free(cairo_surface_t *s);
#endif
