/* bs_jpeg.c — Baseline (SOF0) + Progressive (SOF2) JPEG decoder, PNG fallback, bilinear scaler, LRU cache. */
#include "bs_jpeg.h"
#define bs_wcag_contrast_blocks_needed(s, n) ((void)(s), (void)(n), 0)   /* unused here */
#include "g80app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BS_MAX_IMG_FILE (16u * 1024u * 1024u)
#define BS_MAX_IMG_DIM  8192

/* ---------------------------------------------------------------- JPEG Decoder */

static const uint8_t ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

typedef struct {
    int valid;
    uint8_t fast_len[256];
    uint8_t fast_sym[256];
    int maxcode[17];     /* max code + 1 (shifted) or -1 */
    int valoffset[17];
    uint8_t symbols[256];
    int nsyms;
} jpeg_huff;

typedef struct {
    int id;
    int h, v;
    int tq;
    int td, ta;
    int dc_pred;
    int w, h_px;
    int stride;
    uint8_t *plane;
    int16_t *coeffs;     /* used for SOF2 progressive */
} jpeg_comp;

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;

    int progressive;
    int width, height;
    int ncomp;
    jpeg_comp comp[3];
    int max_h, max_v;
    int mcu_w, mcu_h;
    int restart_interval;

    uint16_t qt[4][64];
    int qt_valid[4];
    jpeg_huff huff_dc[4];
    jpeg_huff huff_ac[4];

    /* Bit reader state */
    uint32_t bitbuf;
    int bitcnt;
    int marker;
    int eobrun;
} jpeg_dec;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((unsigned)p[0] << 8) | p[1]);
}

static int build_huff(jpeg_huff *h, const uint8_t counts[16], const uint8_t *syms, int nsyms)
{
    memset(h, 0, sizeof *h);
    if (nsyms > 256) return -1;
    memcpy(h->symbols, syms, (size_t)nsyms);
    h->nsyms = nsyms;

    int code = 0;
    int k = 0;
    for (int bits = 1; bits <= 16; bits++) {
        int c = counts[bits - 1];
        if (c == 0) {
            h->maxcode[bits] = -1;
        } else {
            h->valoffset[bits] = k - code;
            if (bits <= 8) {
                for (int j = 0; j < c; j++) {
                    int prefix = code << (8 - bits);
                    int nfill = 1 << (8 - bits);
                    for (int f = 0; f < nfill; f++) {
                        int idx = prefix + f;
                        if (idx < 256) {
                            h->fast_len[idx] = (uint8_t)bits;
                            h->fast_sym[idx] = syms[k + j];
                        }
                    }
                    code++;
                }
            } else {
                code += c;
            }
            h->maxcode[bits] = code;
            k += c;
        }
        code <<= 1;
    }
    h->valid = 1;
    return 0;
}

static uint8_t next_entropy_byte(jpeg_dec *j)
{
    if (j->marker) return 0;
    if (j->pos >= j->len) { j->marker = 0xD9; return 0; }
    uint8_t b = j->data[j->pos++];
    if (b == 0xFF) {
        while (j->pos < j->len && j->data[j->pos] == 0xFF) j->pos++;
        if (j->pos >= j->len) { j->marker = 0xD9; return 0; }
        uint8_t m = j->data[j->pos++];
        if (m == 0x00) return 0xFF;
        j->marker = m;
        return 0;
    }
    return b;
}

static void fill_bits(jpeg_dec *j)
{
    while (j->bitcnt <= 24) {
        uint8_t b = next_entropy_byte(j);
        j->bitbuf |= (uint32_t)b << (24 - j->bitcnt);
        j->bitcnt += 8;
    }
}

static int get_bits(jpeg_dec *j, int n)
{
    if (n == 0) return 0;
    if (j->bitcnt < n) fill_bits(j);
    uint32_t v = j->bitbuf >> (32 - n);
    j->bitbuf <<= n;
    j->bitcnt -= n;
    return (int)v;
}

static int get_bit(jpeg_dec *j)
{
    if (j->bitcnt < 1) fill_bits(j);
    int v = (int)(j->bitbuf >> 31);
    j->bitbuf <<= 1;
    j->bitcnt -= 1;
    return v;
}

static int extend_sign(int v, int n)
{
    if (n <= 0) return 0;
    int vt = 1 << (n - 1);
    if (v < vt) v -= (1 << n) - 1;
    return v;
}

static int huff_decode(jpeg_dec *j, const jpeg_huff *h)
{
    if (!h->valid) return -1;
    if (j->bitcnt < 16) fill_bits(j);
    uint8_t top8 = (uint8_t)(j->bitbuf >> 24);
    int fl = h->fast_len[top8];
    if (fl > 0) {
        j->bitbuf <<= fl;
        j->bitcnt -= fl;
        return h->fast_sym[top8];
    }
    int code = 0;
    for (int bits = 1; bits <= 16; bits++) {
        code = (code << 1) | get_bit(j);
        if (h->maxcode[bits] >= 0 && code < h->maxcode[bits]) {
            int idx = code + h->valoffset[bits];
            if (idx >= 0 && idx < h->nsyms) return h->symbols[idx];
            return -1;
        }
    }
    return -1;
}

static void reset_restart(jpeg_dec *j)
{
    for (int i = 0; i < 3; i++) j->comp[i].dc_pred = 0;
    j->bitbuf = 0;
    j->bitcnt = 0;
    j->marker = 0;
    j->eobrun = 0;
}

/* Check and consume RSTn marker if expected at restart interval. */
static void handle_restart(jpeg_dec *j)
{
    if (j->marker == 0) {
        /* Align to byte boundary and peek marker */
        j->bitcnt -= (j->bitcnt & 7);
        while (j->bitcnt >= 8) {
            /* If we buffered a stuffed 0, discard; otherwise rewind pos */
            if (j->pos > 0) j->pos--;
            j->bitcnt -= 8;
        }
        j->bitbuf = 0;
        j->bitcnt = 0;
        while (j->pos < j->len && j->data[j->pos] == 0xFF) {
            if (j->pos + 1 < j->len && j->data[j->pos + 1] == 0xFF) { j->pos++; continue; }
            if (j->pos + 1 < j->len && j->data[j->pos + 1] >= 0xD0 && j->data[j->pos + 1] <= 0xD7) {
                j->pos += 2;
            }
            break;
        }
    }
    reset_restart(j);
}

static uint8_t clamp8(int v)
{
    if (v <= 0) return 0;
    if (v >= 255) return 255;
    return (uint8_t)v;
}

/* Fixed-point integer IDCT (Loeffler/stb_image style, 12-bit scaling). */
#define F2F(x) ((int32_t)((x) * 4096.0 + 0.5))

static void idct_block(const int16_t coef[64], const uint16_t qt[64], uint8_t *out, int stride)
{
    int32_t ws[64];
    for (int i = 0; i < 8; i++) {
        /* Fast all-AC-zero column shortcut */
        if (coef[8 + i] == 0 && coef[16 + i] == 0 && coef[24 + i] == 0 &&
            coef[32 + i] == 0 && coef[40 + i] == 0 && coef[48 + i] == 0 && coef[56 + i] == 0) {
            int32_t dc = ((int32_t)coef[i] * (int32_t)qt[i]) * 4;
            ws[i] = ws[8 + i] = ws[16 + i] = ws[24 + i] =
            ws[32 + i] = ws[40 + i] = ws[48 + i] = ws[56 + i] = dc;
            continue;
        }
        int32_t s0 = (int32_t)coef[0 + i] * (int32_t)qt[0 + i];
        int32_t s2 = (int32_t)coef[16 + i] * (int32_t)qt[16 + i];
        int32_t s4 = (int32_t)coef[32 + i] * (int32_t)qt[32 + i];
        int32_t s6 = (int32_t)coef[48 + i] * (int32_t)qt[48 + i];
        int32_t p2 = s2, p3 = s6;
        int32_t p1 = (p2 + p3) * F2F(0.5411961);
        int32_t t2 = p1 + p3 * F2F(-1.847759065);
        int32_t t3 = p1 + p2 * F2F(0.765366865);
        p2 = s0; p3 = s4;
        int32_t t0 = (p2 + p3) * 4096;
        int32_t t1 = (p2 - p3) * 4096;
        int32_t x0 = t0 + t3 + 512;
        int32_t x3 = t0 - t3 + 512;
        int32_t x1 = t1 + t2 + 512;
        int32_t x2 = t1 - t2 + 512;

        int32_t a0 = (int32_t)coef[56 + i] * (int32_t)qt[56 + i];
        int32_t a1 = (int32_t)coef[40 + i] * (int32_t)qt[40 + i];
        int32_t a2 = (int32_t)coef[24 + i] * (int32_t)qt[24 + i];
        int32_t a3 = (int32_t)coef[8 + i] * (int32_t)qt[8 + i];
        p3 = a0 + a2;
        int32_t p4 = a1 + a3;
        p1 = a0 + a3;
        p2 = a1 + a2;
        int32_t p5 = (p3 + p4) * F2F(1.175875602);
        t0 = a0 * F2F(0.298631336);
        t1 = a1 * F2F(2.053119869);
        t2 = a2 * F2F(3.072711026);
        t3 = a3 * F2F(1.501321110);
        p1 = p5 + p1 * F2F(-0.899976223);
        p2 = p5 + p2 * F2F(-2.562915447);
        p3 = p3 * F2F(-1.961570560);
        p4 = p4 * F2F(-0.390180644);
        t3 += p1 + p4;
        t2 += p2 + p3;
        t1 += p2 + p4;
        t0 += p1 + p3;

        ws[0 + i]  = (x0 + t3) >> 10;
        ws[56 + i] = (x0 - t3) >> 10;
        ws[8 + i]  = (x1 + t2) >> 10;
        ws[48 + i] = (x1 - t2) >> 10;
        ws[16 + i] = (x2 + t1) >> 10;
        ws[40 + i] = (x2 - t1) >> 10;
        ws[24 + i] = (x3 + t0) >> 10;
        ws[32 + i] = (x3 - t0) >> 10;
    }

    for (int r = 0; r < 8; r++) {
        const int32_t *w = &ws[r * 8];
        int32_t p2 = w[2], p3 = w[6];
        int32_t p1 = (p2 + p3) * F2F(0.5411961);
        int32_t t2 = p1 + p3 * F2F(-1.847759065);
        int32_t t3 = p1 + p2 * F2F(0.765366865);
        int32_t t0 = (w[0] + w[4]) * 4096;
        int32_t t1 = (w[0] - w[4]) * 4096;
        int32_t x0 = t0 + t3 + 65536 + (128 << 17);
        int32_t x3 = t0 - t3 + 65536 + (128 << 17);
        int32_t x1 = t1 + t2 + 65536 + (128 << 17);
        int32_t x2 = t1 - t2 + 65536 + (128 << 17);

        int32_t a0 = w[7], a1 = w[5], a2 = w[3], a3 = w[1];
        p3 = a0 + a2;
        int32_t p4 = a1 + a3;
        p1 = a0 + a3;
        p2 = a1 + a2;
        int32_t p5 = (p3 + p4) * F2F(1.175875602);
        t0 = a0 * F2F(0.298631336);
        t1 = a1 * F2F(2.053119869);
        t2 = a2 * F2F(3.072711026);
        t3 = a3 * F2F(1.501321110);
        p1 = p5 + p1 * F2F(-0.899976223);
        p2 = p5 + p2 * F2F(-2.562915447);
        p3 = p3 * F2F(-1.961570560);
        p4 = p4 * F2F(-0.390180644);
        t3 += p1 + p4;
        t2 += p2 + p3;
        t1 += p2 + p4;
        t0 += p1 + p3;

        uint8_t *dst = out + r * stride;
        dst[0] = clamp8((x0 + t3) >> 17);
        dst[7] = clamp8((x0 - t3) >> 17);
        dst[1] = clamp8((x1 + t2) >> 17);
        dst[6] = clamp8((x1 - t2) >> 17);
        dst[2] = clamp8((x2 + t1) >> 17);
        dst[5] = clamp8((x2 - t1) >> 17);
        dst[3] = clamp8((x3 + t0) >> 17);
        dst[4] = clamp8((x3 - t0) >> 17);
    }
}

static int decode_baseline_block(jpeg_dec *j, jpeg_comp *c, int16_t coef[64])
{
    memset(coef, 0, 64 * sizeof(int16_t));
    int sym = huff_decode(j, &j->huff_dc[c->td]);
    if (sym < 0 || sym > 15) return -1;
    int diff = sym ? extend_sign(get_bits(j, sym), sym) : 0;
    c->dc_pred += diff;
    coef[0] = (int16_t)c->dc_pred;

    int k = 1;
    while (k < 64) {
        int rs = huff_decode(j, &j->huff_ac[c->ta]);
        if (rs < 0) return -1;
        int s = rs & 15;
        int r = (rs >> 4) & 15;
        if (s == 0) {
            if (r == 15) { k += 16; continue; }
            break;
        }
        k += r;
        if (k >= 64) return -1;
        coef[ZIGZAG[k]] = (int16_t)extend_sign(get_bits(j, s), s);
        k++;
    }
    return 0;
}

static int decode_prog_block(jpeg_dec *j, jpeg_comp *c, int16_t *coef, int ss, int se, int ah, int al)
{
    if (ss == 0) {
        if (ah == 0) {
            int sym = huff_decode(j, &j->huff_dc[c->td]);
            if (sym < 0 || sym > 15) return -1;
            int diff = sym ? extend_sign(get_bits(j, sym), sym) : 0;
            c->dc_pred += diff;
            coef[0] = (int16_t)(c->dc_pred * (1 << al));
        } else {
            if (get_bit(j)) coef[0] = (int16_t)(coef[0] + (1 << al));
        }
        return 0;
    }

    if (ah == 0) {
        if (j->eobrun > 0) {
            j->eobrun--;
            return 0;
        }
        for (int k = ss; k <= se; k++) {
            int rs = huff_decode(j, &j->huff_ac[c->ta]);
            if (rs < 0) return -1;
            int s = rs & 15;
            int r = (rs >> 4) & 15;
            if (s == 0) {
                if (r < 15) {
                    j->eobrun = (1 << r) - 1;
                    if (r > 0) j->eobrun += get_bits(j, r);
                    return 0;
                }
                k += 15;
                continue;
            }
            k += r;
            if (k > se || k >= 64) return -1;
            int v = extend_sign(get_bits(j, s), s);
            coef[ZIGZAG[k]] = (int16_t)(v * (1 << al));
        }
        return 0;
    }

    /* AC refinement scan (ah > 0) */
    int bit_pos = 1 << al;
    int k = ss;
    if (j->eobrun == 0) {
        for (; k <= se; k++) {
            int rs = huff_decode(j, &j->huff_ac[c->ta]);
            if (rs < 0) return -1;
            int s = rs & 15;
            int r = (rs >> 4) & 15;
            int new_v = 0;
            if (s == 0) {
                if (r < 15) {
                    j->eobrun = (1 << r) + get_bits(j, r);
                    break;
                }
            } else {
                if (s != 1) return -1;
                new_v = get_bit(j) ? bit_pos : -bit_pos;
            }
            do {
                int zi = ZIGZAG[k];
                if (coef[zi] != 0) {
                    if (get_bit(j)) {
                        if ((coef[zi] & bit_pos) == 0)
                            coef[zi] = (int16_t)(coef[zi] >= 0 ? coef[zi] + bit_pos : coef[zi] - bit_pos);
                    }
                } else {
                    if (r == 0) {
                        coef[zi] = (int16_t)new_v;
                        break;
                    }
                    r--;
                }
                k++;
            } while (k <= se);
        }
    }
    if (j->eobrun > 0) {
        for (; k <= se; k++) {
            int zi = ZIGZAG[k];
            if (coef[zi] != 0 && get_bit(j)) {
                if ((coef[zi] & bit_pos) == 0)
                    coef[zi] = (int16_t)(coef[zi] >= 0 ? coef[zi] + bit_pos : coef[zi] - bit_pos);
            }
        }
        j->eobrun--;
    }
    return 0;
}

static int parse_sof(jpeg_dec *j, size_t seg_pos, size_t seg_len, int prog)
{
    if (seg_len < 6) return -1;
    if (j->data[seg_pos] != 8) return -1; /* 8-bit samples only */
    j->progressive = prog;
    j->height = (int)rd16(j->data + seg_pos + 1);
    j->width = (int)rd16(j->data + seg_pos + 3);
    j->ncomp = j->data[seg_pos + 5];
    if (j->width <= 0 || j->height <= 0 || j->width > BS_MAX_IMG_DIM || j->height > BS_MAX_IMG_DIM)
        return -1;
    if ((j->ncomp != 1 && j->ncomp != 3) || seg_len < (size_t)(6 + 3 * j->ncomp)) return -1;

    j->max_h = 1;
    j->max_v = 1;
    for (int i = 0; i < j->ncomp; i++) {
        jpeg_comp *c = &j->comp[i];
        c->id = j->data[seg_pos + 6 + i * 3];
        uint8_t hv = j->data[seg_pos + 7 + i * 3];
        c->h = (hv >> 4) & 15;
        c->v = hv & 15;
        c->tq = j->data[seg_pos + 8 + i * 3];
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->tq > 3) return -1;
        if (c->h > j->max_h) j->max_h = c->h;
        if (c->v > j->max_v) j->max_v = c->v;
    }
    j->mcu_w = (j->width + j->max_h * 8 - 1) / (j->max_h * 8);
    j->mcu_h = (j->height + j->max_v * 8 - 1) / (j->max_v * 8);

    for (int i = 0; i < j->ncomp; i++) {
        jpeg_comp *c = &j->comp[i];
        int bx = j->mcu_w * c->h;
        int by = j->mcu_h * c->v;
        c->stride = bx * 8;
        c->w = bx * 8;
        c->h_px = by * 8;
        c->plane = calloc((size_t)c->stride * (size_t)c->h_px, 1);
        if (!c->plane) return -1;
        if (prog) {
            c->coeffs = calloc((size_t)bx * (size_t)by * 64u, sizeof(int16_t));
            if (!c->coeffs) return -1;
        }
    }
    return 0;
}

static int parse_sos(jpeg_dec *j, size_t seg_pos, size_t seg_len)
{
    if (seg_len < 4) return -1;
    int ns = j->data[seg_pos];
    if (ns < 1 || ns > j->ncomp || seg_len != (size_t)(4 + 2 * ns)) return -1;

    int scan_idx[3];
    for (int i = 0; i < ns; i++) {
        int cid = j->data[seg_pos + 1 + i * 2];
        uint8_t tdta = j->data[seg_pos + 2 + i * 2];
        int found = -1;
        for (int k = 0; k < j->ncomp; k++) {
            if (j->comp[k].id == cid) { found = k; break; }
        }
        if (found < 0) return -1;
        j->comp[found].td = (tdta >> 4) & 15;
        j->comp[found].ta = tdta & 15;
        if (j->comp[found].td > 3 || j->comp[found].ta > 3) return -1;
        scan_idx[i] = found;
    }
    int ss = j->data[seg_pos + 1 + ns * 2];
    int se = j->data[seg_pos + 2 + ns * 2];
    uint8_t ahal = j->data[seg_pos + 3 + ns * 2];
    int ah = (ahal >> 4) & 15;
    int al = ahal & 15;
    if (ss > se || se >= 64) return -1;

    j->pos = seg_pos + seg_len;
    reset_restart(j);

    int todo = j->restart_interval;
    if (!j->progressive) {
        int16_t coef[64];
        for (int my = 0; my < j->mcu_h; my++) {
            for (int mx = 0; mx < j->mcu_w; mx++) {
                for (int si = 0; si < ns; si++) {
                    jpeg_comp *c = &j->comp[scan_idx[si]];
                    if (!j->qt_valid[c->tq]) return -1;
                    for (int vy = 0; vy < c->v; vy++) {
                        for (int hx = 0; hx < c->h; hx++) {
                            if (decode_baseline_block(j, c, coef) < 0) return -1;
                            int px = (mx * c->h + hx) * 8;
                            int py = (my * c->v + vy) * 8;
                            idct_block(coef, j->qt[c->tq], c->plane + py * c->stride + px, c->stride);
                        }
                    }
                }
                if (j->restart_interval > 0 && --todo == 0) {
                    todo = j->restart_interval;
                    if (!(my == j->mcu_h - 1 && mx == j->mcu_w - 1)) handle_restart(j);
                }
            }
        }
    } else if (ns == 1) {
        /* Non-interleaved progressive scan */
        jpeg_comp *c = &j->comp[scan_idx[0]];
        int bx = (j->width * c->h + j->max_h * 8 - 1) / (j->max_h * 8);
        int by = (j->height * c->v + j->max_v * 8 - 1) / (j->max_v * 8);
        int stride_b = j->mcu_w * c->h;
        for (int y = 0; y < by; y++) {
            for (int x = 0; x < bx; x++) {
                int16_t *coef = c->coeffs + ((size_t)y * stride_b + x) * 64u;
                if (decode_prog_block(j, c, coef, ss, se, ah, al) < 0) return -1;
                if (j->restart_interval > 0 && --todo == 0) {
                    todo = j->restart_interval;
                    if (!(y == by - 1 && x == bx - 1)) handle_restart(j);
                }
            }
        }
    } else {
        /* Interleaved progressive DC scan */
        for (int my = 0; my < j->mcu_h; my++) {
            for (int mx = 0; mx < j->mcu_w; mx++) {
                for (int si = 0; si < ns; si++) {
                    jpeg_comp *c = &j->comp[scan_idx[si]];
                    int stride_b = j->mcu_w * c->h;
                    for (int vy = 0; vy < c->v; vy++) {
                        for (int hx = 0; hx < c->h; hx++) {
                            int bx = mx * c->h + hx;
                            int by = my * c->v + vy;
                            int16_t *coef = c->coeffs + ((size_t)by * stride_b + bx) * 64u;
                            if (decode_prog_block(j, c, coef, ss, se, ah, al) < 0) return -1;
                        }
                    }
                }
                if (j->restart_interval > 0 && --todo == 0) {
                    todo = j->restart_interval;
                    if (!(my == j->mcu_h - 1 && mx == j->mcu_w - 1)) handle_restart(j);
                }
            }
        }
    }

    /* Advance past any remaining entropy bytes up to next marker */
    if (j->marker == 0) {
        while (j->pos < j->len) {
            if (j->data[j->pos] == 0xFF) {
                if (j->pos + 1 < j->len && j->data[j->pos + 1] == 0x00) { j->pos += 2; continue; }
                if (j->pos + 1 < j->len && j->data[j->pos + 1] == 0xFF) { j->pos++; continue; }
                break;
            }
            j->pos++;
        }
    } else {
        /* Rewind 2 bytes so main marker loop reads this marker */
        if (j->pos >= 2) j->pos -= 2;
        j->marker = 0;
    }
    return 0;
}

static int decode_jpeg_mem(const uint8_t *data, size_t len, uint32_t **out_px, int *out_w, int *out_h)
{
    if (len < 4 || data[0] != 0xFF || data[1] != 0xD8) return -1;
    jpeg_dec *j = calloc(1, sizeof *j);
    if (!j) return -1;
    j->data = data;
    j->len = len;
    j->pos = 2;

    int rc = -1;
    int saw_sof = 0, saw_sos = 0;

    while (j->pos + 1 < j->len) {
        if (j->data[j->pos] != 0xFF) { j->pos++; continue; }
        while (j->pos < j->len && j->data[j->pos] == 0xFF) j->pos++;
        if (j->pos >= j->len) break;
        uint8_t m = j->data[j->pos++];
        if (m == 0x00) continue;
        if (m == 0xD9) { rc = 0; break; } /* EOI */
        if (m >= 0xD0 && m <= 0xD7) continue;

        if (j->pos + 2 > j->len) break;
        size_t seg_len = rd16(j->data + j->pos);
        if (seg_len < 2 || j->pos + seg_len > j->len) break;
        size_t p = j->pos + 2;
        size_t plen = seg_len - 2;

        if (m == 0xDB) { /* DQT */
            size_t off = 0;
            while (off < plen) {
                uint8_t pq_tq = j->data[p + off++];
                int pq = (pq_tq >> 4) & 15;
                int tq = pq_tq & 15;
                if (tq > 3 || pq > 1) goto fail;
                size_t need = pq ? 128 : 64;
                if (off + need > plen) goto fail;
                for (int i = 0; i < 64; i++) {
                    j->qt[tq][ZIGZAG[i]] = pq ? rd16(j->data + p + off + i * 2) : j->data[p + off + i];
                }
                j->qt_valid[tq] = 1;
                off += need;
            }
            j->pos += seg_len;
        } else if (m == 0xC4) { /* DHT */
            size_t off = 0;
            while (off < plen) {
                if (off + 17 > plen) goto fail;
                uint8_t tc_th = j->data[p + off++];
                int tc = (tc_th >> 4) & 15;
                int th = tc_th & 15;
                if (tc > 1 || th > 3) goto fail;
                const uint8_t *counts = j->data + p + off;
                off += 16;
                int nsyms = 0;
                for (int i = 0; i < 16; i++) nsyms += counts[i];
                if (off + (size_t)nsyms > plen) goto fail;
                jpeg_huff *dst = tc ? &j->huff_ac[th] : &j->huff_dc[th];
                if (build_huff(dst, counts, j->data + p + off, nsyms) < 0) goto fail;
                off += (size_t)nsyms;
            }
            j->pos += seg_len;
        } else if (m == 0xDD) { /* DRI */
            if (plen != 2) goto fail;
            j->restart_interval = (int)rd16(j->data + p);
            j->pos += seg_len;
        } else if (m == 0xC0 || m == 0xC2) { /* SOF0 / SOF2 */
            if (saw_sof) goto fail;
            if (parse_sof(j, p, plen, m == 0xC2) < 0) goto fail;
            saw_sof = 1;
            j->pos += seg_len;
        } else if (m == 0xDA) { /* SOS */
            if (!saw_sof) goto fail;
            if (parse_sos(j, p, plen) < 0) goto fail;
            saw_sos = 1;
        } else {
            j->pos += seg_len;
        }
    }

    if (!saw_sof || !saw_sos) goto fail;
    rc = 0;

    if (j->progressive) {
        for (int i = 0; i < j->ncomp; i++) {
            jpeg_comp *c = &j->comp[i];
            if (!j->qt_valid[c->tq]) goto fail;
            int bx = j->mcu_w * c->h;
            int by = j->mcu_h * c->v;
            for (int y = 0; y < by; y++) {
                for (int x = 0; x < bx; x++) {
                    const int16_t *coef = c->coeffs + ((size_t)y * bx + x) * 64u;
                    idct_block(coef, j->qt[c->tq], c->plane + (y * 8) * c->stride + (x * 8), c->stride);
                }
            }
        }
    }

    /* Assemble RGB24 surface pixels (0x00RRGGBB) with nearest/bilinear chroma upsampling */
    uint32_t *px = malloc((size_t)j->width * (size_t)j->height * sizeof(uint32_t));
    if (!px) goto fail;

    if (j->ncomp == 1) {
        const jpeg_comp *c0 = &j->comp[0];
        for (int y = 0; y < j->height; y++) {
            const uint8_t *row = c0->plane + y * c0->stride;
            uint32_t *dst = px + y * j->width;
            for (int x = 0; x < j->width; x++) {
                uint32_t g = row[x];
                dst[x] = (g << 16) | (g << 8) | g;
            }
        }
    } else {
        const jpeg_comp *cy = &j->comp[0];
        const jpeg_comp *ccb = &j->comp[1];
        const jpeg_comp *ccr = &j->comp[2];
        int fast_420 = (cy->h == 2 && cy->v == 2 && ccb->h == 1 && ccb->v == 1 && ccr->h == 1 && ccr->v == 1);
        int fast_444 = (cy->h == 1 && cy->v == 1 && ccb->h == 1 && ccb->v == 1 && ccr->h == 1 && ccr->v == 1);
        for (int y = 0; y < j->height; y++) {
            int yy = (cy->h == j->max_h && cy->v == j->max_v) ? y : (y * cy->v / j->max_v);
            const uint8_t *py_row = cy->plane + yy * cy->stride;
            const uint8_t *pcb_row = ccb->plane + (fast_420 ? (y >> 1) : (y * ccb->v / j->max_v)) * ccb->stride;
            const uint8_t *pcr_row = ccr->plane + (fast_420 ? (y >> 1) : (y * ccr->v / j->max_v)) * ccr->stride;
            uint32_t *dst = px + y * j->width;
            for (int x = 0; x < j->width; x++) {
                int Y = fast_420 || fast_444 ? py_row[x] : py_row[x * cy->h / j->max_h];
                int cx_cb = fast_420 ? (x >> 1) : (fast_444 ? x : (x * ccb->h / j->max_h));
                int cx_cr = fast_420 ? (x >> 1) : (fast_444 ? x : (x * ccr->h / j->max_h));
                int cb = pcb_row[cx_cb] - 128;
                int cr = pcr_row[cx_cr] - 128;
                int r = Y + ((5743 * cr + 2048) >> 12);
                int g = Y + ((-1410 * cb - 2925 * cr + 2048) >> 12);
                int b = Y + ((7258 * cb + 2048) >> 12);
                dst[x] = ((uint32_t)clamp8(r) << 16) | ((uint32_t)clamp8(g) << 8) | (uint32_t)clamp8(b);
            }
        }
    }

    *out_px = px;
    *out_w = j->width;
    *out_h = j->height;
    rc = 0;

fail:
    for (int i = 0; i < 3; i++) {
        free(j->comp[i].plane);
        free(j->comp[i].coeffs);
    }
    free(j);
    return rc;
}

int bs_decode_image_file(const char *path, uint32_t **out_px, int *out_w, int *out_h)
{
    if (!path || !out_px || !out_w || !out_h) return -1;
    size_t len = 0;
    char *raw = g80_read_file(path, BS_MAX_IMG_FILE, &len);
    if (!raw) return -1;
    const uint8_t *u = (const uint8_t *)raw;

    if (len >= 4 && u[0] == 0xFF && u[1] == 0xD8) {
        int rc = decode_jpeg_mem(u, len, out_px, out_w, out_h);
        free(raw);
        return rc;
    }
    free(raw);

    /* Fallback: PNG via libpng12 / Cairo */
    if (len >= 8) {
        cairo_surface_t *s = g80_png_load(path);
        if (!s) return -1;
        int w = cairo_image_surface_get_width(s);
        int h = cairo_image_surface_get_height(s);
        int stride = cairo_image_surface_get_stride(s);
        const uint8_t *src = cairo_image_surface_get_data(s);
        if (w <= 0 || h <= 0 || !src) { cairo_surface_destroy(s); return -1; }
        uint32_t *px = malloc((size_t)w * (size_t)h * sizeof(uint32_t));
        if (!px) { cairo_surface_destroy(s); return -1; }
        for (int y = 0; y < h; y++) {
            const uint32_t *sr = (const uint32_t *)(src + y * stride);
            memcpy(px + y * w, sr, (size_t)w * sizeof(uint32_t));
        }
        cairo_surface_destroy(s);
        *out_px = px;
        *out_w = w;
        *out_h = h;
        return 0;
    }
    return -1;
}

/* ---------------------------------------------------------------- Bilinear Scaler + LRU Cache */

/* Sample bilinear RGB24 from source pixels at sub-pixel (fx, fy) in 16.16 fixed point. */
static uint32_t sample_bilinear(const uint32_t *src, int sw, int sh, int32_t fx16, int32_t fy16)
{
    int x0 = fx16 >> 16;
    int y0 = fy16 >> 16;
    int wx = (fx16 >> 8) & 0xFF;
    int wy = (fy16 >> 8) & 0xFF;
    if (x0 < 0) { x0 = 0; wx = 0; }
    if (y0 < 0) { y0 = 0; wy = 0; }
    int x1 = x0 + 1;
    int y1 = y0 + 1;
    if (x0 >= sw - 1) { x0 = sw - 1; x1 = sw - 1; wx = 0; }
    if (y0 >= sh - 1) { y0 = sh - 1; y1 = sh - 1; wy = 0; }

    uint32_t p00 = src[y0 * sw + x0];
    uint32_t p10 = src[y0 * sw + x1];
    uint32_t p01 = src[y1 * sw + x0];
    uint32_t p11 = src[y1 * sw + x1];

    int iwx = 256 - wx, iwy = 256 - wy;
    int w00 = iwx * iwy;
    int w10 = wx * iwy;
    int w01 = iwx * wy;
    int w11 = wx * wy;

    uint32_t r = (((p00 >> 16) & 0xFF) * (uint32_t)w00 + ((p10 >> 16) & 0xFF) * (uint32_t)w10 +
                  ((p01 >> 16) & 0xFF) * (uint32_t)w01 + ((p11 >> 16) & 0xFF) * (uint32_t)w11 + 32768u) >> 16;
    uint32_t g = (((p00 >> 8) & 0xFF) * (uint32_t)w00 + ((p10 >> 8) & 0xFF) * (uint32_t)w10 +
                  ((p01 >> 8) & 0xFF) * (uint32_t)w01 + ((p11 >> 8) & 0xFF) * (uint32_t)w11 + 32768u) >> 16;
    uint32_t b = ((p00 & 0xFF) * (uint32_t)w00 + (p10 & 0xFF) * (uint32_t)w10 +
                  (p01 & 0xFF) * (uint32_t)w01 + (p11 & 0xFF) * (uint32_t)w11 + 32768u) >> 16;
    return (r << 16) | (g << 8) | b;
}

static cairo_surface_t *scale_crop_surface(const uint32_t *src, int bw, int bh,
                                           int w, int h, int focus_top, int crop_mode)
{
    double scale = crop_mode
        ? ((double)w / bw > (double)h / bh ? (double)w / bw : (double)h / bh)
        : ((double)w / bw < (double)h / bh ? (double)w / bw : (double)h / bh);

    int sw = (int)lround(bw * scale);
    int sh = (int)lround(bh * scale);
    if (sw < 1) sw = 1;
    if (sh < 1) sh = 1;

    int out_w = crop_mode ? w : sw;
    int out_h = crop_mode ? h : sh;
    int x0 = crop_mode ? ((sw - w) > 0 ? (sw - w) / 2 : 0) : 0;
    int y0 = crop_mode ? ((sh - h) > 0 ? (focus_top ? (sh - h) / 3 : (sh - h) / 2) : 0) : 0;

    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, out_w, out_h);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surf);
        return NULL;
    }
    cairo_surface_flush(surf);
    uint8_t *dst_buf = cairo_image_surface_get_data(surf);
    int dst_stride = cairo_image_surface_get_stride(surf);

    double inv_x = (double)bw / (double)sw;
    double inv_y = (double)bh / (double)sh;
    for (int dy = 0; dy < out_h; dy++) {
        int32_t fy16 = (int32_t)(((dy + y0 + 0.5) * inv_y - 0.5) * 65536.0);
        uint32_t *row = (uint32_t *)(dst_buf + dy * dst_stride);
        for (int dx = 0; dx < out_w; dx++) {
            int32_t fx16 = (int32_t)(((dx + x0 + 0.5) * inv_x - 0.5) * 65536.0);
            row[dx] = sample_bilinear(src, bw, bh, fx16, fy16);
        }
    }
    cairo_surface_mark_dirty(surf);
    return surf;
}

typedef struct {
    char *path;
    int w, h;
    int focus_top;
    int crop_mode; /* 1 = cropped, 0 = fit */
    cairo_surface_t *surf;
} cache_item;

typedef struct {
    char *path;
    int w, h;
    int needed;
} hero_block_item;

struct bs_img_cache {
    int max_items;
    cache_item *items;
    int count;
    hero_block_item blocks[32];
    int nblocks;
};

bs_img_cache *bs_img_cache_new(int max_items)
{
    bs_img_cache *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->max_items = max_items > 0 ? max_items : 48;
    c->items = calloc((size_t)c->max_items, sizeof(cache_item));
    if (!c->items) { free(c); return NULL; }
    return c;
}

void bs_img_cache_clear(bs_img_cache *c)
{
    if (!c) return;
    for (int i = 0; i < c->count; i++) {
        free(c->items[i].path);
        if (c->items[i].surf) cairo_surface_destroy(c->items[i].surf);
    }
    c->count = 0;
    for (int i = 0; i < c->nblocks; i++) free(c->blocks[i].path);
    c->nblocks = 0;
}

void bs_img_cache_free(bs_img_cache *c)
{
    if (!c) return;
    bs_img_cache_clear(c);
    free(c->items);
    free(c);
}

static cairo_surface_t *cache_lookup(bs_img_cache *c, const char *path, int w, int h,
                                     int focus_top, int crop_mode)
{
    for (int i = 0; i < c->count; i++) {
        cache_item *it = &c->items[i];
        if (it->w == w && it->h == h && it->focus_top == focus_top &&
            it->crop_mode == crop_mode && strcmp(it->path, path) == 0) {
            cache_item hit = *it;
            memmove(&c->items[i], &c->items[i + 1], (size_t)(c->count - 1 - i) * sizeof(cache_item));
            c->items[c->count - 1] = hit;
            return hit.surf;
        }
    }
    return NULL;
}

static void cache_insert(bs_img_cache *c, const char *path, int w, int h,
                         int focus_top, int crop_mode, cairo_surface_t *surf)
{
    if (c->count >= c->max_items) {
        free(c->items[0].path);
        if (c->items[0].surf) cairo_surface_destroy(c->items[0].surf);
        memmove(&c->items[0], &c->items[1], (size_t)(c->max_items - 1) * sizeof(cache_item));
        c->count = c->max_items - 1;
    }
    size_t plen = strlen(path) + 1;
    char *p = malloc(plen);
    if (!p) { cairo_surface_destroy(surf); return; }
    memcpy(p, path, plen);
    c->items[c->count++] = (cache_item){p, w, h, focus_top, crop_mode, surf};
}

cairo_surface_t *bs_img_get_cropped(bs_img_cache *c, const char *path, int w, int h, int focus_top)
{
    if (!c || !path || !*path || w <= 0 || h <= 0) return NULL;
    cairo_surface_t *hit = cache_lookup(c, path, w, h, focus_top ? 1 : 0, 1);
    if (hit) return hit;

    uint32_t *px = NULL;
    int bw = 0, bh = 0;
    if (bs_decode_image_file(path, &px, &bw, &bh) < 0) return NULL;
    cairo_surface_t *surf = scale_crop_surface(px, bw, bh, w, h, focus_top ? 1 : 0, 1);
    free(px);
    if (!surf) return NULL;
    cache_insert(c, path, w, h, focus_top ? 1 : 0, 1, surf);
    return surf;
}

cairo_surface_t *bs_img_get_fit_width(bs_img_cache *c, const char *path, int max_w, int max_h,
                                      int *out_w, int *out_h)
{
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!c || !path || !*path || max_w <= 0 || max_h <= 0) return NULL;
    cairo_surface_t *hit = cache_lookup(c, path, max_w, max_h, 0, 0);
    if (hit) {
        if (out_w) *out_w = cairo_image_surface_get_width(hit);
        if (out_h) *out_h = cairo_image_surface_get_height(hit);
        return hit;
    }

    uint32_t *px = NULL;
    int bw = 0, bh = 0;
    if (bs_decode_image_file(path, &px, &bw, &bh) < 0) return NULL;
    cairo_surface_t *surf = scale_crop_surface(px, bw, bh, max_w, max_h, 0, 0);
    free(px);
    if (!surf) return NULL;
    if (out_w) *out_w = cairo_image_surface_get_width(surf);
    if (out_h) *out_h = cairo_image_surface_get_height(surf);
    cache_insert(c, path, max_w, max_h, 0, 0, surf);
    return surf;
}

int bs_img_needs_hero_blocks(bs_img_cache *c, const char *path, int w, int h)
{
    if (!c || !path || !*path || w <= 0 || h <= 0) return 0;
    for (int i = 0; i < c->nblocks; i++) {
        if (c->blocks[i].w == w && c->blocks[i].h == h && strcmp(c->blocks[i].path, path) == 0) {
            return c->blocks[i].needed;
        }
    }
    cairo_surface_t *surf = bs_img_get_cropped(c, path, w, h, 1);
    int res = 0;
    if (surf) {
        cairo_surface_flush(surf);
        const uint8_t *data = cairo_image_surface_get_data(surf);
        int stride = cairo_image_surface_get_stride(surf);
        int top = (int)(h * 0.52);
        int bottom = h - 20 > top + 1 ? h - 20 : top + 1;
        int right = (int)(w * 0.85) > 24 ? (int)(w * 0.85) : 24;
        double samples[160 * 3];
        int n = 0;
        for (int iy = 0; iy < 10; iy++) {
            int vy = (int)(top + (bottom - top) * (iy + 0.5) / 10.0);
            if (vy < 0) vy = 0;
            if (vy >= h) vy = h - 1;
            double f = (vy - h * 0.25) / (h * 0.75);
            if (f < 0.0) f = 0.0;
            if (f > 1.0) f = 1.0;
            double shade = 0.94 * f;
            for (int ix = 0; ix < 16; ix++) {
                int vx = (int)(20 + (right - 20) * (ix + 0.5) / 16.0);
                if (vx < 0) vx = 0;
                if (vx >= w) vx = w - 1;
                const uint32_t *px = (const uint32_t *)(data + vy * stride + vx * 4);
                uint32_t v = *px;
                samples[n * 3 + 0] = ((v >> 16) & 0xFF) * (1.0 - shade);
                samples[n * 3 + 1] = ((v >> 8) & 0xFF) * (1.0 - shade);
                samples[n * 3 + 2] = (v & 0xFF) * (1.0 - shade);
                n++;
            }
        }
        res = bs_wcag_contrast_blocks_needed(samples, n);
    }
    if (c->nblocks >= 32) {
        free(c->blocks[0].path);
        memmove(&c->blocks[0], &c->blocks[1], 31 * sizeof(hero_block_item));
        c->nblocks = 31;
    }
    size_t plen = strlen(path) + 1;
    char *p = malloc(plen);
    if (p) {
        memcpy(p, path, plen);
        c->blocks[c->nblocks++] = (hero_block_item){p, w, h, res};
    }
    return res;
}
