/* sr_put.c: see sr_put.h. One picture at a time. */
#include "sr_put.h"
#include <string.h>

#ifndef G80_HOST
#include <sys/ipc.h>
#include <sys/shm.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <cairo/cairo-xlib.h>

static struct { Display *d; XImage *im; XShmSegmentInfo info; GC gc; cairo_surface_t *s; } G;
static int failed;
static int on_error(Display *d, XErrorEvent *e) { (void)d; (void)e; failed = 1; return 0; }

static cairo_surface_t *shared(cairo_surface_t *t, int w, int h)
{
    if (G.s || cairo_surface_get_type(t) != CAIRO_SURFACE_TYPE_XLIB) return NULL;
    Display *d = cairo_xlib_surface_get_display(t);
    Visual *v = cairo_xlib_surface_get_visual(t);
    if (!XShmQueryExtension(d) || cairo_xlib_surface_get_depth(t) != 24 || !v) return NULL;
    XImage *im = XShmCreateImage(d, v, 24, ZPixmap, NULL, &G.info, (unsigned)w, (unsigned)h);
    if (!im) return NULL;
    size_t size = (size_t)im->bytes_per_line * (size_t)h;
    G.info.shmaddr = (char *)-1;
    G.info.shmid = im->bits_per_pixel == 32 && im->red_mask == 0xff0000 ? shmget(IPC_PRIVATE, size, IPC_CREAT | 0600) : -1;
    if (G.info.shmid >= 0) G.info.shmaddr = shmat(G.info.shmid, NULL, 0);
    if (G.info.shmaddr != (char *)-1) {
        XSync(d, False);
        XErrorHandler old = XSetErrorHandler(on_error);          /* the server may refuse: then as before */
        failed = 0;
        G.info.readOnly = False;
        if (!XShmAttach(d, &G.info)) failed = 1;
        XSync(d, False);
        XSetErrorHandler(old);
    }
    if (G.info.shmid >= 0) shmctl(G.info.shmid, IPC_RMID, NULL);  /* gone with the last of us two, also after a crash */
    if (G.info.shmaddr == (char *)-1 || failed) {
        if (G.info.shmaddr != (char *)-1) shmdt(G.info.shmaddr);
        XDestroyImage(im);
        return NULL;
    }
    im->data = G.info.shmaddr;
    G.d = d; G.im = im;
    G.gc = XCreateGC(d, cairo_xlib_surface_get_drawable(t), 0, NULL);
    G.s = cairo_image_surface_create_for_data((unsigned char *)im->data, CAIRO_FORMAT_RGB24, w, h, im->bytes_per_line);
    return G.s;
}

static int show(cairo_t *cr, cairo_surface_t *s, int y, int y0, int n)
{
    cairo_surface_t *t = cairo_get_target(cr);
    if (s != G.s || cairo_surface_get_type(t) != CAIRO_SURFACE_TYPE_XLIB || cairo_xlib_surface_get_display(t) != G.d) return 0;
    cairo_surface_flush(t);
    XShmPutImage(G.d, cairo_xlib_surface_get_drawable(t), G.gc, G.im, 0, y0, 0, y + y0, (unsigned)G.im->width, (unsigned)n, False);
    XSync(G.d, False);                                            /* the server has read it: the next frame may be drawn */
    cairo_surface_mark_dirty_rectangle(t, 0, y + y0, G.im->width, n);
    return 1;
}
int sr_put_shared(void) { return G.s != NULL; }
void sr_put_wait(void) { if (G.d) XSync(G.d, False); }
static void unshare(cairo_surface_t *s)
{
    if (!s || s != G.s) return;
    XShmDetach(G.d, &G.info);
    XSync(G.d, False);
    XFreeGC(G.d, G.gc);
    G.im->data = NULL;
    XDestroyImage(G.im);
    shmdt(G.info.shmaddr);
    memset(&G, 0, sizeof G);
}
#else
static cairo_surface_t *shared(cairo_surface_t *t, int w, int h) { (void)t; (void)w; (void)h; return NULL; }
static int show(cairo_t *cr, cairo_surface_t *s, int y, int y0, int n) { (void)cr; (void)s; (void)y; (void)y0; (void)n; return 0; }
int sr_put_shared(void) { return 0; }
void sr_put_wait(void) { }
static void unshare(cairo_surface_t *s) { (void)s; }
#endif

cairo_surface_t *sr_put_new(cairo_t *cr, int w, int h)
{
    cairo_surface_t *s = shared(cairo_get_target(cr), w, h);
    return s ? s : cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
}

void sr_put_show(cairo_t *cr, cairo_surface_t *s, int y, int y0, int n)
{
    if (show(cr, s, y, y0, n)) return;
    cairo_surface_mark_dirty(s);
    cairo_set_source_surface(cr, s, 0, y);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_rectangle(cr, 0, y + y0, cairo_image_surface_get_width(s), n);
    cairo_fill(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
}

void sr_put_free(cairo_surface_t *s)
{
    if (!s) return;
    cairo_surface_finish(s);
    unshare(s);
    cairo_surface_destroy(s);
}
