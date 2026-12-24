/* sr_flow.c: see sr_flow.h */
#include "sr_flow.h"
#include <math.h>
#include <string.h>

typedef struct { double w, hl, hr; int light; } geo;

/* parts 0, 1: turned all the way, left and right of the front; 2, 3: 3/4 ...; FL_PARTS - 1: the front */
static geo geo_of(int part)
{
    double a = part == FL_PARTS - 1 ? 0 : 1 - (double)(part / 2) / FL_Q;
    double far = FL_S * (1 - .22 * a), near = FL_S * (1 - .04 * a);
    geo g = { FL_S + (FL_SIDE - FL_S) * a, part & 1 ? far : near, part & 1 ? near : far, (int)(256 - 90 * a) };
    return g;
}

int fl_part(int q)
{
    int a = q < 0 ? -q : q;
    if (!a) return FL_PARTS - 1;
    if (a > FL_Q) a = FL_Q;
    return 2 * (FL_Q - a) + (q > 0);
}

int fl_width(int part) { return (int)(geo_of(part).w + .5); }
size_t fl_bytes(int part) { return (size_t)fl_width(part) * FL_ROWS * 2; }
size_t fl_offset(int part) { size_t n = FL_HEAD; for (int i = 0; i < part; i++) n += fl_bytes(i); return n; }

int fl_x(int q)
{
    double a = fabs((double)q / FL_Q), one = FL_S / 2 + 30 + FL_SIDE / 2, x = a < 1 ? a * one : one + (a - 1) * FL_STEP;
    return (int)floor(FL_W / 2 + (q < 0 ? -x : x) - fl_width(fl_part(q)) / 2. + .5);
}

void fl_head(uint8_t *out, uint32_t size)
{
    memcpy(out, "SRFLOW01", 8);
    memset(out + 8, 0, 8);
    for (int i = 0; i < 4; i++) out[8 + i] = (uint8_t)(size >> 8 * i);
}

/* column x (its middle): where the cover starts and ends, counted from the picture's first row */
static void column(const geo *g, int part, double x, double *y0, double *y1)
{
    double u = x / fl_width(part), h = g->hl + (g->hr - g->hl) * u;
    *y1 = FL_S - (FL_S - h) * .35;
    *y0 = *y1 - h;
}

void fl_render(const uint32_t *im, int n, int part, int ss, uint16_t *out)
{
    static const uint8_t BAYER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    geo g = geo_of(part);
    int w = fl_width(part);
    for (int x = 0; x < w; x++) {
        double y0, y1;
        column(&g, part, x + .5, &y0, &y1);
        int base = (int)(y1 + .5);
        for (int y = 0; y < FL_ROWS; y++) {
            double r = 0, gr = 0, b = 0, l = g.light / 256.;
            int m = y - base - 2, dark = y >= base && m < 0;            /* the 2 dark rows between cover and floor */
            if (m >= 90) dark = 1;
            if (m >= 0 && !dark) l *= .31 * (90 - m) / 90;
            for (int s = 0; !dark && s < ss * ss; s++) {
                double u = (x + (s % ss + .5) / ss) / w, v = (y + (s / ss + .5) / ss);
                v = m >= 0 ? 1 - (v - base - 2) / (y1 - y0) : (v - y0) / (y1 - y0);
                int sx = (int)(u * n), sy = (int)(v * n);
                sy = sy < 0 ? 0 : sy >= n ? n - 1 : sy;                  /* the edge row keeps the cover's colour: fl_blit blends it */
                uint32_t c = im ? im[sy * n + (sx >= n ? n - 1 : sx)] : 0x2a2f36;
                r += c >> 16 & 255; gr += c >> 8 & 255; b += c & 255;
            }
            double k = l / (ss * ss), d = (BAYER[y & 3][x & 3] + .5) / 16;
            int R = (int)(r * k * 31 / 255 + d), G = (int)(gr * k * 63 / 255 + d), B = (int)(b * k * 31 / 255 + d);
            if (r + gr + b == 0) R = G = B = 0;
            out[y * w + x] = (uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
        }
    }
}

static inline uint32_t wide(uint32_t c)
{
    uint32_t r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return 0xff000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}

void fl_blit(uint32_t *band, int stride, const uint16_t *pic, int part, int x)
{
    /* per angle, made once: the first and the last full column of each row, and the edge pixel of each column with its share */
    static struct { int ready; int16_t from[FL_ROWS], to[FL_ROWS]; uint16_t ey[FL_S]; uint8_t ea[FL_S]; } T[FL_PARTS];
    int w = fl_width(part);
    if (!T[part].ready) {
        geo g = geo_of(part);
        for (int y = 0; y < FL_ROWS; y++) { T[part].from[y] = (int16_t)w; T[part].to[y] = 0; }
        for (int i = 0; i < w; i++) {
            double y0, y1;
            column(&g, part, i + .5, &y0, &y1);
            int top = (int)ceil(y0 - 1e-6), end = (int)(y1 + .5) + 92;
            T[part].ey[i] = (uint16_t)(top ? top - 1 : 0);
            T[part].ea[i] = (uint8_t)(top ? (top - y0) * 255 : 0);
            for (int y = top; y < end && y < FL_ROWS; y++) {
                if (i < T[part].from[y]) T[part].from[y] = (int16_t)i;
                if (i + 1 > T[part].to[y]) T[part].to[y] = (int16_t)(i + 1);
            }
        }
        T[part].ready = 1;
    }
    band += FL_Y * stride;
    for (int y = 0; y < FL_ROWS; y++) {
        int a = T[part].from[y], b = T[part].to[y];
        if (x + a < 0) a = -x;
        if (x + b > FL_W) b = FL_W - x;
        const uint16_t *s = pic + y * w;
        uint32_t *d = band + y * stride + x;
        for (int i = a; i < b; i++) d[i] = wide(s[i]);
    }
    for (int i = 0; i < w; i++) {
        uint32_t k = T[part].ea[i];
        if (!k || x + i < 0 || x + i >= FL_W) continue;
        uint32_t *d = band + T[part].ey[i] * stride + x + i, s = wide(pic[T[part].ey[i] * w + i]), o = *d;
        *d = 0xff000000u | (((s & 0xff00ff) * k + (o & 0xff00ff) * (255 - k)) >> 8 & 0xff00ff) |
             (((s & 0xff00) * k + (o & 0xff00) * (255 - k)) >> 8 & 0xff00);
    }
}
