/* surround.c: 5.1 albums from the card, in the manner of the iPod: a menu, the new albums, Cover Flow, albums, artists, songs, Now
 * Playing. The sound is made by the app's service (surroundd.py), so it goes on behind other apps.
 *
 *   jog dial: move; push: open / play; BACK: one level up; tilt left/right: previous / next song (SEEK: the service
 *   gets it from the launcher, whatever is on the screen)
 *   Now Playing: the dial to the left of "previous" is on the time bar; push there: the dial winds the song (push: play /
 *   pause, BACK: done)
 *   touch: rows, covers, buttons, the time bar; lists scroll under the finger
 *   MENU, or the three lines at the top right: the side menu (the car's Sound screen, shuffle, resume playback ...)
 *   the queue: + beside a song (dial: tilt right on it), or the side menu for what is selected; its songs play after the
 *   current one, then the album goes on. The title bar shows how many wait and opens the queue
 *   Suggestions, and "More Like This" in the side menu: albums and mixes (sr_suggest.c). With every album some songs like it go to the player; with
 *   Autoplay on they play when the album is over, also while this screen is closed
 *   "Store in Jukebox" in the side menu of an album: a copy on the car's internal disk (sr_store.py), which plays without the card's; Settings lists them
 *
 * A format (AC-3, DTS) is played only after the sound check: the names of the six speakers, then one question.
 * Titles for the launcher (test.sh reads them): "main", "albums", "now <song>", ...
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <glob.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "bs_jpeg.h"
#include "g80_jukebox.h"
#include "g80app.h"
#include "sr_flow.h"
#include "sr_lib.h"
#include "sr_link.h"
#include "sr_put.h"
#include "sr_suggest.h"
#include "sr_taste.h"

#define W G80_APP_W
#define H G80_APP_H
#define TOP 72                  /* the title bar */
#define ROW 96
#define BIG 400                 /* cover size kept in memory */
#define SMALL 80
#define KEEP 24                 /* big covers kept: 24 x 640 KB */
#define COL_BG 0x000000ffu
#define COL_SEL1 0x3f8ff0ffu
#define COL_SEL2 0x1b5fc4ffu

enum { S_MAIN, S_SEARCH, S_FLOW, S_ALBUMS, S_ARTISTS, S_ARTIST, S_TRACKS, S_SONGS, S_NOW, S_SETTINGS, S_QUEUE, S_NEW, S_SUGGEST, S_MOODS, S_JUKE, S_CHECK };
enum { M_SEARCH, M_NOW, M_FLOW, M_ALBUMS, M_ARTISTS, M_SONGS, M_SHUFFLE, M_SETTINGS, M_QUEUE, M_NEW, M_SUGGEST, M_N };       /* kept in surround.json: new ones at the end */
enum { R_NONE, R_FLAG, R_RAW, R_STEREO };
#define MB_W 104                /* the menu button in the title bar */
#define QB_W 132                /* the queue's button beside it */
#define P_QUEUE 200             /* app.press: the queue's button, the menu button; P_ITEM + i: a line of the menu */
#define P_MENU 201
#define P_ITEM 202
#define QUEUE_MAX 100           /* as in surroundd.py */
#define TAIL 60                 /* suggested songs that go with an album, and the length of a mix: four hours */
#define RECS 20                 /* albums on a screen of suggestions */
/* what a screen of suggestions shows (screen.arg): an album (0 ...): those like it; else */
#define SG_YOU (-1)
#define SG_NONE (-99999)        /* nothing computed */
#define SG_MOOD(i) (-100 - (i))
#define SG_GENRE(i) (-1000 - (i))
#define SG_VIBE(i) (-2000 - (i))
#define SG_YEARS(y) (-3000 - (y) / 10)
static const char *const ROUTE[] = { "", "flag", "raw", "stereo" };
static const char *const FMT[] = { "ac3", "dts" };
static const char *const FMT_NAME[] = { "AC-3", "DTS" };

typedef struct { int type, arg, sel; double scroll; } screen;
typedef struct { cairo_surface_t *big, *small; int big_no, small_no; unsigned used; uint16_t *side, *mid; int no_file; cairo_surface_t *dev; } art;

typedef struct {
    g80_app *a;
    sr_lib lib;
    art *art;
    bs_img_cache *dec;
    unsigned tick;
    int want_big, want_small, load_t;
    screen st[8];
    int depth;
    sr_link *link;
    sr_status ps;
    uint64_t ps_at, up_since;
    int *q, nq;                 /* the player's list as songs of ours (-1: not on this card) */
    int own, gen;               /* so many of them are the list's, the others the driver queued; which list this is */
    int base; char mix[80];     /* so many of those are the album's, the others are suggested; 0: a mix, and its name */
    int up[QUEUE_MAX], nup;     /* the driver's queue: places in q */
    int up_id, qu_zone, qu_sel; /* its screen: the selected song (place in q); the dial is on the buttons, on this one */
    int sure, was_sure, sure_t; /* "Clear all?" was pressed once */
    int routes[2];
    char last_note[20];
    char say[96];                       /* the bubble */
    int say_t;
    /* lists */
    int down, drag; double down_y, down_scroll, last_y, vel; uint64_t last_t; int glide_t;
    double flow; int flow_t; int down_x; double down_flow;
    int main_items[M_N], main_n;
    int show; int show_t;       /* the cover beside the menu */
    int press;                  /* a Now Playing button under the finger */
    /* sound check */
    int ck_fmt, ck_route, ck_step, ck_ran;   /* step 0 volume, 1 listen, 2 question, 3 result */
    int *pend, npend, pend_i; int pend_shuffle, pend_queue, pend_mix; double pend_pos; char pend_name[80];
    /* search */
    char sr_q[64];
    sr_hit *sr_hits; int sr_cap, sr_nres;
    int sr_sym, kb_zone, kb_sel;
    /* continue */
    char last_path[1024]; double last_pos;
    cairo_surface_t *flow_s;
    struct { int al; cairo_surface_t *s; } dev_big;     /* the last big cover, on the X server's side */
    struct { int on, al, mid, fd, part; size_t at, len; uint8_t *buf; } fj;     /* the flow picture that is being read */
    int fj_t, flow_shown;
    struct { int frames, draw_max, late; double draw, t, blit, wait, put; } fs;
    /* side menu */
    int menu, menu_sel, menu_it[8], menu_n;             /* 1: the menu, 2: its page "More Like This" */
    int more_al, more_song, more_alone;                 /* that page: like this album, this song (-1: none); opened without the menu */
    int resume;                 /* go on by itself after the start of the car */
    int autoplay;               /* similar songs after an album */
    int len_of; double len;     /* the last song the player had open, and its real length: it names none while it is stopped */
    /* winding: the dial on the time bar */
    int sk_on;                  /* the dial winds */
    double sk_to;               /* the place that was chosen; -1: none, the player's counts */
    int sk_i, sk_gen;           /* in this song of this list */
    int sk_t;                   /* the timer that sends it after the last click; 0: sent */
    int sk_id; uint64_t sk_sent, sk_ack;        /* its number, when it was sent, when the player had it */
    int sk_run, sk_dir; uint64_t sk_click;      /* clicks in one fast turn */
    int min;                    /* 1: Minimize was picked; 2: opened again where it was, the player's list is not here yet */
    char min_at[600], min_q[64];        /* the screens Minimize left, as in surround.json; the search */
    /* suggestions */
    sr_suggest *sg;
    sr_taste taste; int taste_in;       /* it has come from the player */
    sr_rec rec[RECS]; int nrec, rec_arg, rec_you;       /* rec_you: "For You" knew something about the driver */
    cairo_surface_t *mix_s; int mix_al[4], mix_big;     /* the picture of a mix: four covers */
    /* the Jukebox, as the player says */
    int jk_up;                          /* it is there */
    char jk_op; char jk_name[256]; int jk_pct, jk_free;        /* at work: 's' store, 'd' drop, 0; on this folder; free: MB */
    char *jk_wait;                      /* "\tFOLDER\tFOLDER\t": they come next */
    int stale;                          /* an album is gone: the library must be read again */
    char root[41][400]; int nroot;      /* where albums are; the last one is the Jukebox */
} app;

static screen *top(app *p) { return &p->st[p->depth]; }
static int playing(const app *p) { return !strcmp(p->ps.state, "play"); }
static int active(const app *p) { return playing(p) || !strcmp(p->ps.state, "pause") || !strcmp(p->ps.state, "wait"); }
static int cur_song(const app *p) { return p->ps.i >= 0 && p->ps.i < p->nq ? p->q[p->ps.i] : -1; }
static double song_len(const app *p)
{
    int s = cur_song(p);
    return p->ps.dur > 0 ? p->ps.dur : s < 0 ? 0 : s == p->len_of ? p->len : p->lib.songs[s].secs;
}
static double pos_player(app *p)        /* as the player says; it stands still while the car speaks */
{
    double t = p->ps.pos, d = song_len(p);
    if (playing(p) && !p->ps.held) t += (double)(g80_now_ms(p->a) - p->ps_at) / 1000;
    return t > d && d > 0 ? d : t;
}
/* What is shown. A place just chosen counts until the player has it; then until the sound is there, which is a moment behind. */
static double pos_now(app *p)
{
    double t = pos_player(p);
    if (p->sk_to < 0 || p->sk_i != p->ps.i || p->sk_gen != p->gen) return t;
    if (p->sk_t || !p->sk_ack) return p->sk_to;
    return t < p->sk_to && p->sk_to - t < 1 ? p->sk_to : t;
}

/* ---------------------------------------------------------------- covers */
static void load_one(g80_app *a, void *ud);

static cairo_surface_t *cover(app *p, int album, int big)
{
    if (album < 0 || album >= p->lib.nalbums) return NULL;
    art *t = &p->art[album];
    t->used = ++p->tick;
    if (big ? t->big != NULL : t->small != NULL) return big ? t->big : t->small;
    if (!(big ? t->big_no : t->small_no)) {
        if (big) { if (p->want_big < 0) p->want_big = album; } else if (p->want_small < 0) p->want_small = album;
        if (!p->load_t) p->load_t = g80_timer_add(p->a, 5, 0, 0, load_one, p);
    }
    return NULL;
}

static cairo_surface_t *decode(app *p, const char *dir, const char *name, int px)
{
    char f[1200];
    snprintf(f, sizeof f, "%s/%s", dir, name);
    cairo_surface_t *s = bs_img_get_cropped(p->dec, f, px, px, 0);
    return s && cairo_image_surface_get_width(s) == px && cairo_image_surface_get_height(s) == px ? cairo_surface_reference(s) : NULL;
}

/* one file at a time, so the jog dial never waits for a cover */
static void load_one(g80_app *a, void *ud)
{
    app *p = ud;
    p->load_t = 0;
    int al = p->want_big >= 0 ? p->want_big : p->want_small, big = p->want_big >= 0;
    if (big) p->want_big = -1; else p->want_small = -1;
    if (al < 0) return;
    art *t = &p->art[al];
    const char *dir = p->lib.albums[al].dir;
    if (big) {
        int n = 0, old = -1;
        for (int i = 0; i < p->lib.nalbums; i++) if (p->art[i].big) { n++; if (old < 0 || p->art[i].used < p->art[old].used) old = i; }
        if (n >= KEEP) { cairo_surface_destroy(p->art[old].big); p->art[old].big = NULL; }
        t->big = decode(p, dir, "cover.jpg", BIG);
        t->big_no = !t->big;
    } else {
        t->small = decode(p, dir, "thumb.jpg", SMALL);
        if (!t->small) t->small = decode(p, dir, "cover.jpg", SMALL);
        t->small_no = !t->small;
    }
    g80_redraw(a);
}

/* A text that snprintf has cut may end in half a character, and such text stops all drawing. */
static char *whole(char *t)
{
    size_t n = strlen(t), k = n;
    while (k && ((unsigned char)t[k - 1] & 0xC0) == 0x80) k--;
    if (k && (unsigned char)t[k - 1] >= 0xC0) {
        unsigned char c = (unsigned char)t[k - 1];
        if (n - k + 1 < (c >= 0xF0 ? 4u : c >= 0xE0 ? 3u : 2u)) t[k - 1] = 0;
    }
    return t;
}

/* ---------------------------------------------------------------- drawing */
static double text_cut(cairo_t *cr, g80_font f, double px, double x, double y, double w, uint32_t col, const char *s)
{
    if (g80_text_width(cr, f, px, s) <= w) return g80_text(cr, f, px, x, y, col, s);
    char b[512];
    size_t n = strlen(s);
    if (n > sizeof b - 4) n = sizeof b - 4;
    do {
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
        if (n) n--;
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
        size_t m = n;
        while (m && s[m - 1] == ' ') m--;
        memcpy(b, s, m);
        strcpy(b + m, "...");
    } while (n && g80_text_width(cr, f, px, b) > w);
    return g80_text(cr, f, px, x, y, col, b);
}

static void note_glyph(cairo_t *cr, double cx, double cy, double s, uint32_t col)
{
    g80_set_color(cr, col);
    for (int i = 0; i < 2; i++) {
        double x = cx + (i ? .27 : -.27) * s, y = cy + (i ? .26 : .34) * s;
        cairo_save(cr);
        cairo_translate(cr, x - .07 * s, y);
        cairo_scale(cr, .15 * s, .11 * s);
        cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
        cairo_restore(cr);
        cairo_fill(cr);
        cairo_rectangle(cr, x + .03 * s, y - .62 * s, .05 * s, .62 * s);
        cairo_fill(cr);
    }
    cairo_move_to(cr, cx - .24 * s, cy - .28 * s);
    cairo_line_to(cr, cx + .35 * s, cy - .36 * s);
    cairo_line_to(cr, cx + .35 * s, cy - .2 * s);
    cairo_line_to(cr, cx - .24 * s, cy - .12 * s);
    cairo_fill(cr);
}

/* The same picture on the X server's side: it goes through the socket once, not at every redraw. */
static cairo_surface_t *at_server(cairo_t *cr, cairo_surface_t *im)
{
    int w = cairo_image_surface_get_width(im), h = cairo_image_surface_get_height(im);
    cairo_surface_t *d = cairo_surface_create_similar(cairo_get_target(cr), CAIRO_CONTENT_COLOR, w, h);
    cairo_t *c = cairo_create(d);
    cairo_set_source_surface(c, im, 0, 0);
    cairo_paint(c);
    cairo_destroy(c);
    return d;
}

static void draw_cover(app *p, cairo_t *cr, int album, double x, double y, double s, int mirror)
{
    int big = s > SMALL + 1;
    cairo_surface_t *c = cover(p, album, big);
    if (!c && big && album >= 0 && album < p->lib.nalbums) c = p->art[album].small;     /* until the big one is there */
    if (!c) {
        g80_round_rect(cr, x, y, s, s, 4);
        g80_set_color(cr, 0x2a2f36ffu);
        cairo_fill(cr);
        note_glyph(cr, x + s / 2, y + s / 2, s * .5, 0x59636effu);
        return;
    }
    double k = s / cairo_image_surface_get_width(c);
    art *t = &p->art[album];
    if (c == t->small) { if (!t->dev) t->dev = at_server(cr, c); c = t->dev; }
    else {
        if (!p->dev_big.s || p->dev_big.al != album) {
            if (p->dev_big.s) cairo_surface_destroy(p->dev_big.s);
            p->dev_big.s = at_server(cr, c); p->dev_big.al = album;
        }
        c = p->dev_big.s;
    }
    cairo_save(cr);
    cairo_rectangle(cr, x, y, s, s);
    cairo_clip(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, k, k);
    cairo_set_source_surface(cr, c, 0, 0);
    if (k == 1) cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
    if (mirror) {
        double h = mirror;
        cairo_save(cr);
        cairo_rectangle(cr, x, y + s + 2, s, h);
        cairo_clip(cr);
        cairo_translate(cr, x, y + 2 * s + 2);
        cairo_scale(cr, k, -k);
        cairo_set_source_surface(cr, c, 0, 0);
        cairo_paint_with_alpha(cr, .35);
        cairo_restore(cr);
        cairo_pattern_t *g = cairo_pattern_create_linear(0, y + s, 0, y + s + h + 2);
        cairo_pattern_add_color_stop_rgba(g, 0, 0, 0, 0, .1);
        cairo_pattern_add_color_stop_rgba(g, 1, 0, 0, 0, 1);
        cairo_set_source(cr, g);
        cairo_rectangle(cr, x, y + s + 2, s, h + 1);
        cairo_fill(cr);
        cairo_pattern_destroy(g);
    }
}

static void play_glyph(cairo_t *cr, double cx, double cy, double s, int pause, uint32_t col)
{
    g80_set_color(cr, col);
    if (pause) {
        cairo_rectangle(cr, cx - .36 * s, cy - .5 * s, .26 * s, s);
        cairo_rectangle(cr, cx + .1 * s, cy - .5 * s, .26 * s, s);
    } else {
        cairo_move_to(cr, cx - .36 * s, cy - .5 * s);
        cairo_line_to(cr, cx + .5 * s, cy);
        cairo_line_to(cr, cx - .36 * s, cy + .5 * s);
        cairo_close_path(cr);
    }
    cairo_fill(cr);
}

/* lines with a play sign: what plays next */
static void queue_glyph(cairo_t *cr, double cx, double cy, double s, uint32_t col)
{
    g80_set_color(cr, col);
    for (int i = -1; i <= 1; i++) {
        double x = i < 0 ? cx - .06 * s : cx - .5 * s;
        cairo_rectangle(cr, x, cy + i * .34 * s - .06 * s, cx + .5 * s - x, .12 * s);
        cairo_fill(cr);
    }
    cairo_move_to(cr, cx - .5 * s, cy - .58 * s); cairo_line_to(cr, cx - .16 * s, cy - .36 * s); cairo_line_to(cr, cx - .5 * s, cy - .14 * s);
    cairo_close_path(cr);
    cairo_fill(cr);
}

/* + : add to the queue; a tick: it is in the queue */
static void add_glyph(cairo_t *cr, double cx, double cy, int in, int sel)
{
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 25, 0, 2 * M_PI);
    g80_set_color(cr, in ? sel ? G80_COL_TEXT : COL_SEL1 : sel ? 0xffffff30u : 0x39424dffu);
    cairo_fill(cr);
    g80_set_color(cr, in && sel ? COL_SEL2 : G80_COL_TEXT);
    cairo_set_line_width(cr, 5);
    if (in) { cairo_move_to(cr, cx - 12, cy); cairo_line_to(cr, cx - 3, cy + 10); cairo_line_to(cr, cx + 13, cy - 10); }
    else { cairo_move_to(cr, cx - 13, cy); cairo_line_to(cr, cx + 13, cy); cairo_move_to(cr, cx, cy - 13); cairo_line_to(cr, cx, cy + 13); }
    cairo_stroke(cr);
}

static int queue_button(const app *p) { int t = p->st[p->depth].type; return t != S_CHECK && (p->nup || t == S_QUEUE); }

static void top_bar(app *p, cairo_t *cr, const char *t)
{
    cairo_pattern_t *g = cairo_pattern_create_linear(0, 0, 0, TOP);
    cairo_pattern_add_color_stop_rgb(g, 0, .23, .25, .28);
    cairo_pattern_add_color_stop_rgb(g, 1, .10, .11, .13);
    cairo_set_source(cr, g);
    cairo_rectangle(cr, 0, 0, W, TOP);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
    double w = g80_text_width(cr, G80_FONT_BOLD, 44, t);
    int qb = queue_button(p);
    if (w > (qb ? 690 : 950)) text_cut(cr, G80_FONT_BOLD, 44, qb ? 40 : 165, 52, 950, G80_COL_TEXT, t);
    else g80_text(cr, G80_FONT_BOLD, 44, (W - w) / 2, 52, G80_COL_TEXT, t);
    if (active(p)) play_glyph(cr, W - (qb ? QB_W + 130 : 136), TOP / 2, 30, !playing(p), COL_SEL1);
    if (top(p)->type == S_CHECK) return;
    if (qb) {
        double x = W - MB_W - QB_W;
        char n[12];
        snprintf(n, sizeof n, "%d", p->nup);
        g80_round_rect(cr, x + 2, 6, QB_W - 4, TOP - 12, 10);
        g80_set_color(cr, p->press == P_QUEUE ? G80_COL_PRESSED : top(p)->type == S_QUEUE ? 0x1b5fc4ffu : 0x323a45ffu);
        cairo_fill(cr);
        double tw = g80_text_width(cr, G80_FONT_BOLD, 34, n), l = x + (QB_W - 48 - tw) / 2;
        queue_glyph(cr, l + 18, TOP / 2, 36, G80_COL_TEXT);
        g80_text(cr, G80_FONT_BOLD, 34, l + 48, 48, G80_COL_TEXT, n);
    }
    if (p->press == P_MENU || p->menu) {
        g80_round_rect(cr, W - MB_W + 8, 6, MB_W - 16, TOP - 12, 10);
        g80_set_color(cr, p->press == P_MENU ? G80_COL_PRESSED : 0x1b5fc4ffu);
        cairo_fill(cr);
    }
    g80_set_color(cr, G80_COL_TEXT);
    for (int i = -1; i <= 1; i++) { cairo_rectangle(cr, W - MB_W / 2 - 20, TOP / 2 + i * 13 - 2.5, 40, 5); cairo_fill(cr); }
}

static void sel_bar(cairo_t *cr, double x, double y, double w, double h)
{
    cairo_pattern_t *g = cairo_pattern_create_linear(0, y, 0, y + h);
    cairo_pattern_add_color_stop_rgb(g, 0, .25, .56, .94);
    cairo_pattern_add_color_stop_rgb(g, 1, .10, .37, .77);
    cairo_set_source(cr, g);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
}

static void mmss(char *b, size_t n, double t)
{
    int s = t > 0 ? (int)(t + .001) : 0;
    if (s >= 3600) snprintf(b, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, n, "%d:%02d", s / 60, s % 60);
}

/* ---------------------------------------------------------------- lists: geometry and contents */
static int album_of_artist(const app *p, int artist, int k)
{
    for (int i = 0; i < p->lib.nalbums; i++) if (p->lib.albums[i].by == artist && !k--) return i;
    return 0;
}

static int album_in_juke(const app *p, int k)   /* by title */
{
    for (int i = 0; i < p->lib.nalbums; i++) if (p->lib.albums[p->lib.by_title[i]].jb && !k--) return p->lib.by_title[i];
    return 0;
}

enum { J_NO, J_IN, J_STORES, J_WAITS, J_GOES };
static int juke_state(const app *p, int al)
{
    const char *f = p->lib.albums[al].folder, *w = p->jk_wait;
    size_t n = strlen(f);
    if (p->jk_op && !strcmp(p->jk_name, f)) return p->jk_op == 's' ? J_STORES : J_GOES;
    for (; w && (w = strstr(w, f)); w++) if (w > p->jk_wait && w[-1] == '\t' && (w[n] == '\t' || !w[n])) return J_WAITS;
    return p->lib.albums[al].jb ? J_IN : J_NO;
}
/* "In Jukebox", "Storing 43%"; "" for an album that has nothing to do with it */
static const char *juke_text(const app *p, int al, char *t, size_t len)
{
    static const char *const T[] = { "", "In Jukebox", "", "Waiting for Jukebox", "Removing" };
    int j = juke_state(p, al);
    if (j == J_STORES) snprintf(t, len, "Storing %d%%", p->jk_pct); else snprintf(t, len, "%s", T[j]);
    return t;
}

#define ADD_W 112               /* + at the right end of a song's row */
#define ADD_W_SR 88             /* the same in the narrow list of the search */
#define AL_Y 446                /* "Add Album" and "More Like This", under the cover */
#define AL_H 84
#define AL_GAP 8
#define SG_BY 446               /* Suggestions: "Play Mix" and "Moods", under the cover */
#define SG_BH 84
#define SG_BGAP 8
#define QU_LW 800               /* the queue on the left, its buttons on the right */
#define SR_LW 520               /* search results pane on the left; keyboard on the right */
#define SR_IN_X 532
#define SR_IN_Y 84
#define SR_IN_W 736
#define SR_IN_H 82
#define SR_KB_Y 182
#define SR_KH 102
#define SR_KG 8
#define SR_KX_GAP 6

static int count(const app *p, const screen *s)
{
    switch (s->type) {
    case S_MAIN: return p->main_n;
    case S_SEARCH: return p->sr_nres;
    case S_ALBUMS: return p->lib.nalbums;
    case S_NEW: return p->lib.nnew;
    case S_ARTISTS: return p->lib.nartists;
    case S_ARTIST: return p->lib.artists[s->arg].n;
    case S_TRACKS: return p->lib.albums[s->arg].n;
    case S_SONGS: return p->lib.nsongs;
    case S_SETTINGS: return 5 + p->jk_up;
    case S_JUKE: { int n = 0; for (int i = 0; i < p->lib.nalbums; i++) n += p->lib.albums[i].jb; return n; }
    case S_QUEUE: return p->nup;
    case S_SUGGEST: return p->nrec;
    case S_MOODS: return sr_mood_count();
    default: return 0;
    }
}
static double list_x(const screen *s) { return s->type == S_TRACKS || s->type == S_SUGGEST ? 440 : 0; }
static double list_w(const screen *s) { return s->type == S_MAIN ? 640 : s->type == S_SEARCH ? SR_LW : s->type == S_QUEUE ? QU_LW : W - list_x(s); }
static double max_scroll(const app *p, const screen *s) { double m = count(p, s) * ROW - (H - TOP); return m > 0 ? m : 0; }
static void clamp_scroll(app *p) { screen *s = top(p); double m = max_scroll(p, s); if (s->scroll > m) s->scroll = m; if (s->scroll < 0) s->scroll = 0; }

/* the buttons of a screen of suggestions; the dial has them before the first album: -2, -1 */
static int sg_buttons(const screen *s) { return s->type != S_SUGGEST ? 0 : s->arg == SG_YOU ? 2 : 1; }

static void show_sel(app *p)
{
    screen *s = top(p);
    if (s->sel * ROW < s->scroll) s->scroll = s->sel * ROW;
    if ((s->sel + 1) * ROW > s->scroll + H - TOP) s->scroll = (s->sel + 1) * ROW - (H - TOP);
    clamp_scroll(p);
}

static void main_menu(app *p)
{
    int had = p->main_n ? p->main_items[p->st[0].sel] : -1, n = 0;
    if (p->lib.nalbums) p->main_items[n++] = M_SEARCH;
    if (p->ps.i >= 0 || p->last_path[0]) p->main_items[n++] = M_NOW;
    if (p->nup) p->main_items[n++] = M_QUEUE;
    if (p->lib.nnew) p->main_items[n++] = M_NEW;
    for (int i = M_FLOW; i < M_SETTINGS; i++) if (p->lib.nalbums) p->main_items[n++] = i;
    if (p->lib.nalbums >= 2) p->main_items[n++] = M_SUGGEST;
    p->main_items[n++] = M_SETTINGS;
    p->main_n = n;
    p->st[0].sel = 0;
    for (int i = 0; i < n; i++) if (p->main_items[i] == had) p->st[0].sel = i;
}

static int queued(const app *p, int song)       /* its place in the driver's queue, or -1 */
{
    for (int i = 0; i < p->nup; i++) if (p->q[p->up[i]] == song) return i;
    return -1;
}

/* What line i of a list stands for, as songs *first ... (an album's lie together): how many, 0 if it is nothing to queue */
static int songs_of(const app *p, const screen *s, int i, int *first)
{
    const sr_lib *l = &p->lib;
    int al = -1;
    if (i < 0 || i >= (s->type == S_FLOW ? l->nalbums : count(p, s))) return 0;
    switch (s->type) {
    case S_TRACKS: *first = l->albums[s->arg].first + i; return 1;
    case S_SONGS: *first = l->song_az[i]; return 1;
    case S_SEARCH:
        if (p->sr_hits[i].kind == SR_HIT_SONG) { *first = p->sr_hits[i].idx; return 1; }
        if (p->sr_hits[i].kind == SR_HIT_ALBUM) al = p->sr_hits[i].idx;
        break;
    case S_ALBUMS: al = l->by_title[i]; break;
    case S_NEW: al = l->by_new[i]; break;
    case S_JUKE: al = album_in_juke(p, i); break;
    case S_SUGGEST: if (i < p->nrec) al = p->rec[i].album; break;
    case S_ARTIST: al = album_of_artist(p, s->arg, i); break;
    case S_FLOW: al = i; break;
    }
    if (al < 0) return 0;
    *first = l->albums[al].first;
    return l->albums[al].n;
}
static int album_of_sel(const app *p, const screen *s, int i)
{
    const sr_lib *l = &p->lib;
    if (s->type == S_NOW) { int cs = cur_song(p); return cs >= 0 ? l->songs[cs].album : -1; }
    if (s->type == S_TRACKS) return s->arg;
    if (s->type == S_ALBUMS && i >= 0 && i < l->nalbums) return l->by_title[i];
    if (s->type == S_NEW && i >= 0 && i < l->nnew) return l->by_new[i];
    if (s->type == S_JUKE && i >= 0 && i < count(p, s)) return album_in_juke(p, i);
    if (s->type == S_SUGGEST && i >= 0 && i < p->nrec) return p->rec[i].album;
    if (s->type == S_ARTIST && i >= 0 && i < l->artists[s->arg].n) return album_of_artist(p, s->arg, i);
    if (s->type == S_FLOW && i >= 0 && i < l->nalbums) return i;
    if (s->type == S_SONGS && i >= 0 && i < l->nsongs) return l->songs[l->song_az[i]].album;
    if (s->type == S_SEARCH && !p->kb_zone && i >= 0 && i < p->sr_nres) {
        if (p->sr_hits[i].kind == SR_HIT_ALBUM) return p->sr_hits[i].idx;
        if (p->sr_hits[i].kind == SR_HIT_SONG) return l->songs[p->sr_hits[i].idx].album;
    }
    return -1;
}
static int all_queued(const app *p, int first, int n)
{
    for (int i = 0; i < n; i++) if (queued(p, first + i) < 0) return 0;
    return n > 0;
}
/* the width of the + at the end of line i, 0: it has none */
static int add_w(const app *p, const screen *s, int i)
{
    if (s->type == S_TRACKS || s->type == S_SONGS || s->type == S_SUGGEST) return ADD_W;
    return s->type == S_SEARCH && p->sr_hits[i].kind == SR_HIT_SONG ? ADD_W_SR : 0;
}

typedef struct { char a[300], b[300], r[40]; int art, now, sub, box; } row;     /* box: 1 empty, 2 ticked */

static void get_row(app *p, const screen *s, int i, row *r)
{
    const sr_lib *l = &p->lib;
    int cs = active(p) ? cur_song(p) : -1;
    memset(r, 0, sizeof *r);
    r->art = -1;
    r->sub = 1;
    switch (s->type) {
    case S_MAIN: {
        static const char *const T[] = { "Search", "Now Playing", "Cover Flow", "Albums", "Artists", "Songs", "Shuffle Songs", "Settings", "Queue", "New", "Suggestions" };
        snprintf(r->a, sizeof r->a, "%s", p->main_items[i] == M_NOW && p->ps.i < 0 ? "Continue" : T[p->main_items[i]]);
        break;
    }
    case S_SEARCH: {
        const sr_hit *h = &p->sr_hits[i];
        if (h->kind == SR_HIT_ARTIST) {
            r->art = album_of_artist(p, h->idx, 0);
            snprintf(r->a, sizeof r->a, "%s", l->artists[h->idx].name);
            snprintf(r->b, sizeof r->b, "Artist  \xc2\xb7  %d album%s", l->artists[h->idx].n, l->artists[h->idx].n == 1 ? "" : "s");
        } else if (h->kind == SR_HIT_ALBUM) {
            const sr_album *a = &l->albums[h->idx];
            r->art = h->idx;
            snprintf(r->a, sizeof r->a, "%s", a->title);
            snprintf(r->b, sizeof r->b, "Album  \xc2\xb7  %s", a->artist);
            r->now = cs >= 0 && l->songs[cs].album == h->idx;
        } else {
            const sr_song *g = &l->songs[h->idx];
            r->art = g->album;
            snprintf(r->a, sizeof r->a, "%s", g->title);
            snprintf(r->b, sizeof r->b, "%s", l->albums[g->album].artist);
            r->now = cs == h->idx;
            r->sub = 0;
        }
        break;
    }
    case S_ALBUMS: case S_NEW: case S_ARTIST: case S_JUKE: {
        int al = s->type == S_ALBUMS ? l->by_title[i] : s->type == S_NEW ? l->by_new[i] : s->type == S_JUKE ? album_in_juke(p, i) : album_of_artist(p, s->arg, i);
        char j[40];
        const sr_album *a = &l->albums[al];
        r->art = al;
        snprintf(r->a, sizeof r->a, "%s", a->title);
        if (s->type != S_ARTIST) snprintf(r->b, sizeof r->b, "%s", a->artist);
        else if (a->year) snprintf(r->b, sizeof r->b, "%d", a->year);
        else snprintf(r->b, sizeof r->b, "%d songs", a->n);
        if (s->type == S_JUKE) snprintf(j, sizeof j, "%s", a->card ? "" : "Not on this card"); else juke_text(p, al, j, sizeof j);
        size_t bl = strlen(r->b);
        if (j[0]) { snprintf(r->b + bl, sizeof r->b - bl, "  \xc2\xb7  %s", j); whole(r->b); }
        r->now = cs >= 0 && l->songs[cs].album == al;
        break;
    }
    case S_ARTISTS:
        r->art = album_of_artist(p, i, 0);
        snprintf(r->a, sizeof r->a, "%s", l->artists[i].name);
        snprintf(r->b, sizeof r->b, "%d album%s", l->artists[i].n, l->artists[i].n == 1 ? "" : "s");
        break;
    case S_TRACKS: {
        const sr_song *g = &l->songs[l->albums[s->arg].first + i];
        snprintf(r->a, sizeof r->a, "%d.  %s", g->no, g->title);
        if (g->secs > 0) mmss(r->r, sizeof r->r, g->secs);
        r->now = cs == l->albums[s->arg].first + i;
        r->sub = 0;
        break;
    }
    case S_SONGS: {
        const sr_song *g = &l->songs[l->song_az[i]];
        r->art = g->album;
        snprintf(r->a, sizeof r->a, "%s", g->title);
        snprintf(r->b, sizeof r->b, "%s", l->albums[g->album].artist);
        if (g->secs > 0) mmss(r->r, sizeof r->r, g->secs);
        r->now = cs == l->song_az[i];
        r->sub = 0;
        break;
    }
    case S_QUEUE: {
        int q = p->q[p->up[i]];
        const sr_song *g = q >= 0 ? &l->songs[q] : NULL;
        if (g) r->art = g->album;
        snprintf(r->a, sizeof r->a, "%s", g ? g->title : "This song is not here any more");
        if (g) snprintf(r->b, sizeof r->b, "%s", l->albums[g->album].artist);
        if (g && g->secs > 0) mmss(r->r, sizeof r->r, g->secs);
        r->sub = 0;
        break;
    }
    case S_SUGGEST: {
        const sr_rec *rc = &p->rec[i];
        const sr_album *a = &l->albums[rc->album];
        r->art = rc->album;
        snprintf(r->a, sizeof r->a, "%s", a->title);
        if (s->arg == SG_YOU && rc->seed >= 0) snprintf(r->b, sizeof r->b, "%s  \xc2\xb7  like %s", a->artist, l->albums[rc->seed].title);
        else if (rc->reason[0]) snprintf(r->b, sizeof r->b, "%s  \xc2\xb7  %s", a->artist, rc->reason);
        else snprintf(r->b, sizeof r->b, "%s", a->artist);
        whole(r->b);
        r->now = cs >= 0 && l->songs[cs].album == rc->album;
        r->sub = 0;
        break;
    }
    case S_SETTINGS:
        if (i < 2) {
            static const char *const T[] = { "Not checked yet", "Surround", "Surround", "Stereo: the amplifier does not decode it" };
            snprintf(r->a, sizeof r->a, "Sound check: %s", FMT_NAME[i]);
            snprintf(r->b, sizeof r->b, "%s", T[p->routes[i]]);
        } else if (i == 5) {
            screen j = { .type = S_JUKE };
            int n = count(p, &j);
            snprintf(r->a, sizeof r->a, "Jukebox");
            if (n) snprintf(r->b, sizeof r->b, "%d album%s, room for %.1f GB", n, n == 1 ? "" : "s", p->jk_free / 1000.0);
            else snprintf(r->b, sizeof r->b, "Room for %.1f GB. Store albums from their menu", p->jk_free / 1000.0);
            r->sub = n > 0;
        } else {
            snprintf(r->a, sizeof r->a, "%s", i == 2 ? "Autoplay" : i == 3 ? "Resume Playback" : "Music on this card");
            if (i == 2) snprintf(r->b, sizeof r->b, "After an album, songs like it play on");
            else if (i == 3) snprintf(r->b, sizeof r->b, "When the car starts, the music goes on where it was");
            else {
                int na = 0, ns = 0;
                for (int k = 0; k < l->nalbums; k++) if (l->albums[k].card) { na++; ns += l->albums[k].n; }
                snprintf(r->b, sizeof r->b, "%d albums, %d songs", na, ns);
            }
            r->box = i == 2 ? 1 + p->autoplay : i == 3 ? 1 + p->resume : 0;
            r->sub = 0;
        }
        break;
    }
}

static void tick_box(cairo_t *cr, double x, double y, int on, int sel)
{
    g80_round_rect(cr, x, y, 40, 40, 6);
    g80_set_color(cr, 0x0a0d11ffu);
    cairo_fill_preserve(cr);
    g80_set_color(cr, sel ? G80_COL_TEXT : 0x8794a1ffu);
    cairo_set_line_width(cr, 3);
    cairo_stroke(cr);
    if (!on) return;
    g80_set_color(cr, sel ? G80_COL_TEXT : COL_SEL1);
    cairo_set_line_width(cr, 7);
    cairo_move_to(cr, x + 8, y + 20); cairo_line_to(cr, x + 17, y + 30); cairo_line_to(cr, x + 33, y + 8);
    cairo_stroke(cr);
}

static void draw_list(app *p, cairo_t *cr)
{
    screen *s = top(p);
    double x = list_x(s), w = list_w(s);
    int n = count(p, s);
    cairo_save(cr);
    cairo_rectangle(cr, x, TOP, w, H - TOP);
    cairo_clip(cr);
    for (int i = (int)(s->scroll / ROW); i < n; i++) {
        double y = TOP + i * ROW - s->scroll;
        if (y >= H) break;
        row r;
        get_row(p, s, i, &r);
        int sel = i == s->sel && (s->type != S_SEARCH || !p->kb_zone);
        if (sel) sel_bar(cr, x, y, w, ROW - 1);
        g80_set_color(cr, 0x2b3037ffu);
        cairo_rectangle(cr, x, y + ROW - 1, w, 1);
        cairo_fill(cr);
        int add = add_w(p, s, i), first = 0;
        double tx = x + 32, tw = w - 32 - 60, re = x + w - add;         /* re: where the row's text must end */
        if (r.art >= 0) {
            draw_cover(p, cr, r.art, x + 16, y + (ROW - SMALL) / 2, SMALL, 0);
            tx = x + (s->type == S_SEARCH ? 112 : 120);
            tw = w - (tx - x) - (s->type == S_SEARCH ? 52 : 60);
        }
        if (add) {
            g80_set_color(cr, sel ? 0xffffff40u : 0x2b3037ffu);
            cairo_rectangle(cr, re, y + 16, 2, ROW - 33);
            cairo_fill(cr);
            add_glyph(cr, re + add / 2 - 5, y + ROW / 2, songs_of(p, s, i, &first) && queued(p, first) >= 0, sel);
            tw = re - 14 - tx;
        }
        if (r.box) tick_box(cr, x + w - 76, y + 28, r.box == 2, sel);
        else if (r.r[0]) {
            double rx = add ? 18 : 36, q = g80_text_width(cr, G80_FONT_REGULAR, 30, r.r);
            g80_text(cr, G80_FONT_REGULAR, 30, re - rx - q, y + 59, sel ? G80_COL_TEXT : G80_COL_TEXT2, r.r);
            tw = re - rx - q - 18 - tx;
        } else if (r.sub) {
            g80_set_color(cr, sel ? G80_COL_TEXT : 0x6d7884ffu);
            cairo_set_line_width(cr, 5);
            cairo_move_to(cr, x + w - 46, y + 34); cairo_line_to(cr, x + w - 32, y + 48); cairo_line_to(cr, x + w - 46, y + 62);
            cairo_stroke(cr);
        }
        if (r.now) { play_glyph(cr, tx + 12, y + (r.b[0] ? 33 : 49), 24, 0, sel ? G80_COL_TEXT : COL_SEL1); tx += 38; tw -= 38; }
        text_cut(cr, G80_FONT_BOLD, s->type == S_SEARCH ? 34 : 36, tx, y + (r.b[0] ? 45 : 61), tw, G80_COL_TEXT, r.a);
        if (r.b[0]) text_cut(cr, G80_FONT_REGULAR, 30, tx, y + 82, tw, sel ? G80_COL_TEXT : G80_COL_TEXT2, r.b);
    }
    double m = max_scroll(p, s);
    if (m > 0) {
        double hh = H - TOP, k = hh * hh / (hh + m);
        if (k < 40) k = 40;
        g80_set_color(cr, 0xffffff50u);
        g80_round_rect(cr, x + w - 10, TOP + 4 + (hh - 8 - k) * s->scroll / m, 6, k, 3);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

/* ---------------------------------------------------------------- Cover Flow */
#define FL_SIDES 64             /* turned covers kept in memory: 64 x 253 KB */
#define FL_MIDS 6               /* covers with all angles kept: 6 x 1.7 MB */
#define FL_TICK 66              /* 15 pictures a second */

static double wall_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

/* For a cover whose ready-made pictures are not in memory yet. One cover as a slab: columns x0..x0+w, height hl at its left edge and hr at its right, mirrored on the floor. */
static void slab(uint32_t *px, int stride, const uint32_t *im, int n, double x0, double w, double hl, double hr, int light)
{
    int a = (int)ceil(x0), b = (int)ceil(x0 + w);
    int floor_y = FL_Y + FL_S;
    for (int x = a < 0 ? 0 : a; x < b && x < W; x++) {
        double u = (x + .5 - x0) / w;
        int sx = (int)(u * n);
        if (sx < 0) sx = 0;
        if (sx >= n) sx = n - 1;
        double h = hl + (hr - hl) * u;
        int hh = (int)h, base = floor_y - (int)((FL_S - h) * .35), y0 = base - hh;
        uint32_t step = (uint32_t)((double)n * 65536 / h), v = step / 2;
        uint32_t *d = px + y0 * stride + x;
        for (int y = 0; y < hh; y++, v += step, d += stride) {
            uint32_t c = im ? im[(v >> 16) * (uint32_t)n + (uint32_t)sx] : 0x2a2f36;
            *d = light == 256 ? c | 0xff000000u
               : 0xff000000u | ((((c & 0xff00ff) * (uint32_t)light) >> 8) & 0xff00ff) | ((((c & 0xff00) * (uint32_t)light) >> 8) & 0xff00);
        }
        d += 2 * stride;
        v = (uint32_t)n * 65536 - step / 2;
        int mh = FL_H - base - 3 < 90 ? FL_H - base - 3 : 90;
        for (int y = 0; y < mh; y++, v -= step, d += stride) {
            uint32_t c = im ? im[(v >> 16) * (uint32_t)n + (uint32_t)sx] : 0x2a2f36, l = (uint32_t)(light * 80 / 256 * (mh - y) / mh);
            *d = 0xff000000u | ((((c & 0xff00ff) * l) >> 8) & 0xff00ff) | ((((c & 0xff00) * l) >> 8) & 0xff00);
        }
    }
}

static int flow_q(const app *p) { return (int)floor(p->flow * FL_Q + .5); }
static int nearest(int q) { return (int)floor((double)q / FL_Q + .5); }

static const uint16_t *flow_pic(const app *p, int al, int part)
{
    const art *t = &p->art[al];
    if (part < 2) return t->side ? t->side + (part ? fl_bytes(0) / 2 : 0) : NULL;
    return t->mid ? t->mid + (fl_offset(part) - fl_offset(2)) / 2 : NULL;
}

/* The nearest picture that is missing: what is seen first comes first. Also from the main menu, so that Cover Flow opens at once. */
static int flow_missing(const app *p, int *al, int *mid)
{
    static const signed char ORDER[][2] = { { 0, 1 }, { 1, 0 }, { 2, 0 }, { 3, 0 }, { 4, 0 }, { 5, 0 }, { 6, 0 }, { 1, 1 }, { 0, 0 }, { 7, 0 }, { 2, 1 } };
    const screen *s = &p->st[p->depth];
    int c = cur_song(p), at = s->type == S_FLOW ? s->sel : c >= 0 ? p->lib.songs[c].album : 0;
    if (s->type != S_FLOW && s->type != S_MAIN) return 0;
    for (size_t k = 0; k < sizeof ORDER / sizeof *ORDER; k++)
        for (int side = 1; side >= -1; side -= 2) {
            int i = at + side * ORDER[k][0];
            if (i < 0 || i >= p->lib.nalbums || (ORDER[k][1] ? p->art[i].mid : p->art[i].side)) continue;
            /* no file: it is made here, but not while covers move or the menu waits */
            if (p->art[i].no_file && (s->type != S_FLOW || p->flow_t || p->down || p->art[i].big_no)) continue;
            *al = i; *mid = ORDER[k][1];
            return 1;
        }
    return 0;
}

static void flow_drop(app *p) { if (p->fj.on && p->fj.fd >= 0) close(p->fj.fd); free(p->fj.buf); memset(&p->fj, 0, sizeof p->fj); p->fj.fd = -1; }

static void flow_begin(app *p, int al, int mid)
{
    art *t = &p->art[al];
    int n = 0, far = -1;
    for (int i = 0; i < p->lib.nalbums; i++)
        if (mid ? p->art[i].mid : p->art[i].side) { n++; if (far < 0 || abs(i - al) > abs(far - al)) far = i; }
    if (n >= (mid ? FL_MIDS : FL_SIDES)) { uint16_t **o = mid ? &p->art[far].mid : &p->art[far].side; free(*o); *o = NULL; }
    p->fj.al = al; p->fj.mid = mid; p->fj.at = 0; p->fj.part = mid ? 2 : 0; p->fj.fd = -1;
    p->fj.len = mid ? fl_offset(FL_PARTS) - fl_offset(2) : fl_offset(2) - fl_offset(0);
    if (!t->no_file) {
        char f[1200];
        uint8_t h[FL_HEAD], want[FL_HEAD];
        struct stat st, fst;
        off_t at = (off_t)fl_offset(mid ? 2 : 0);
        snprintf(f, sizeof f, "%s/cover.jpg", p->lib.albums[al].dir);
        fl_head(want, stat(f, &st) ? 0 : (uint32_t)st.st_size);
        snprintf(f, sizeof f, "%s/" FL_FILE, p->lib.albums[al].dir);
        int fd = open(f, O_RDONLY);
        if (fd < 0 || fstat(fd, &fst) || fst.st_size != (off_t)fl_offset(FL_PARTS) || read(fd, h, sizeof h) != FL_HEAD || memcmp(h, want, sizeof h)) {
            if (fd >= 0) close(fd);
            t->no_file = 1;
            return;
        }
#ifdef POSIX_FADV_WILLNEED
        posix_fadvise(fd, at, (off_t)p->fj.len, POSIX_FADV_WILLNEED);
#endif
        lseek(fd, at, SEEK_SET);
        p->fj.fd = fd;
    }
    p->fj.buf = malloc(p->fj.len);
    p->fj.on = p->fj.buf != NULL;
    if (!p->fj.on && p->fj.fd >= 0) close(p->fj.fd);
}

/* a few milliseconds of reading at a time: the jog dial never waits */
static void flow_load(g80_app *a, void *ud)
{
    app *p = ud;
    double t0 = wall_ms();
    int al, mid;
    if (!p->fj.on) {
        if (!flow_missing(p, &al, &mid)) { g80_timer_cancel(a, p->fj_t); p->fj_t = 0; return; }
        flow_begin(p, al, mid);
        if (!p->fj.on) return;
    }
    art *t = &p->art[p->fj.al];
    if (top(p)->type == S_FLOW && abs(p->fj.al - top(p)->sel) > 8) { flow_drop(p); return; }
    if (t->no_file) {
        cairo_surface_t *c = cover(p, p->fj.al, 1);
        if (t->big_no) flow_drop(p);
        if (!c || p->flow_t || p->down) return;
        cairo_surface_flush(c);
        fl_render((const uint32_t *)(const void *)cairo_image_surface_get_data(c), BIG, p->fj.part, 1, (uint16_t *)(void *)(p->fj.buf + p->fj.at));
        p->fj.at += fl_bytes(p->fj.part++);
    } else do {
        size_t n = p->fj.len - p->fj.at;
        ssize_t g = read(p->fj.fd, p->fj.buf + p->fj.at, n < 65536 ? n : 65536);
        if (g <= 0) { t->no_file = 1; flow_drop(p); return; }
        p->fj.at += (size_t)g;
    } while (p->fj.at < p->fj.len && wall_ms() - t0 < 10);
    if (p->fj.at < p->fj.len) return;
    *(p->fj.mid ? &t->mid : &t->side) = (uint16_t *)(void *)p->fj.buf;
    p->fj.buf = NULL;
    flow_drop(p);
    if (top(p)->type == S_FLOW && !p->flow_t) g80_redraw(a);
}

static void flow_feed(app *p)
{
    int al, mid;
    if (!p->fj_t && (p->fj.on || flow_missing(p, &al, &mid))) p->fj_t = g80_timer_add(p->a, 1, 20, 0, flow_load, p);
}

static void draw_flow(app *p, cairo_t *cr)
{
    double t0 = wall_ms();
    if (!p->flow_s) p->flow_s = sr_put_new(cr, W, FL_H);
    cairo_surface_flush(p->flow_s);
    uint32_t *px = (uint32_t *)(void *)cairo_image_surface_get_data(p->flow_s);
    int stride = cairo_image_surface_get_stride(p->flow_s) / 4, at = flow_q(p), mid = nearest(at);
    memset(px, 0, (size_t)stride * FL_H * 4);
    /* from the outside in, so the nearer cover lies on top */
    for (int k = 6; k >= 0; k--)
        for (int side = -1; side <= 1; side += 2) {
            int i = mid + side * k, q = i * FL_Q - at, part = fl_part(q), x = fl_x(q);
            if ((!k && side > 0) || i < 0 || i >= p->lib.nalbums || x >= W || x + fl_width(part) <= 0) continue;
            const uint16_t *pic = flow_pic(p, i, part);
            if (pic) { fl_blit(px, stride, pic, part, x); continue; }
            double a = abs(q) < FL_Q ? (double)abs(q) / FL_Q : 1, far = FL_S * (1 - .22 * a), near = FL_S * (1 - .04 * a);
            cairo_surface_t *c = p->art[i].big ? p->art[i].big : p->art[i].small;
            const uint32_t *im = NULL;
            int n = BIG;
            if (c) { cairo_surface_flush(c); im = (const uint32_t *)(const void *)cairo_image_surface_get_data(c); n = cairo_image_surface_get_width(c); }
            slab(px, stride, im, n, x, fl_width(part), q <= 0 ? near : far, q <= 0 ? far : near, (int)(256 - 90 * a));
        }
    p->flow_shown = at;
    double tb = wall_ms();
    cairo_surface_flush(cairo_get_target(cr));
    sr_put_wait();
    double t1 = wall_ms();
    sr_put_show(cr, p->flow_s, TOP, FL_Y, FL_ROWS);
    cairo_surface_flush(cairo_get_target(cr));
    double t2 = wall_ms();
    const sr_album *al = &p->lib.albums[top(p)->sel];
    double w = g80_text_width(cr, G80_FONT_BOLD, 40, al->title);
    if (w > 1160) w = 1160;
    text_cut(cr, G80_FONT_BOLD, 40, (W - w) / 2, 560, 1161, G80_COL_TEXT, al->title);
    w = g80_text_width(cr, G80_FONT_REGULAR, 32, al->artist);
    if (w > 1160) w = 1160;
    text_cut(cr, G80_FONT_REGULAR, 32, (W - w) / 2, 604, 1161, G80_COL_TEXT2, al->artist);
    double t0s = t0;
    t0 = wall_ms() - t0;
    if (p->flow_t) { p->fs.frames++; p->fs.draw += t0; p->fs.blit += tb - t0s; p->fs.wait += t1 - tb; p->fs.put += t2 - t1; if (t0 > p->fs.draw_max) p->fs.draw_max = (int)t0; }
}

/* 15 times a second while covers move: a third of the way, at least one angle */
static void flow_step(g80_app *a, void *ud)
{
    app *p = ud;
    double t = wall_ms();
    if (p->fs.t > 0 && t - p->fs.t > 1.6 * FL_TICK) p->fs.late++;
    p->fs.t = t;
    int to = top(p)->sel * FL_Q, at = flow_q(p), d = to - at;
    if (top(p)->type == S_FLOW && p->down) { if (at != p->flow_shown) g80_redraw(a); return; }
    if (top(p)->type != S_FLOW || !d) {
        g80_timer_cancel(a, p->flow_t);
        p->flow_t = 0; p->fs.t = 0;
        if (top(p)->type == S_FLOW) { p->flow = top(p)->sel; flow_feed(p); g80_redraw(a); }
        return;
    }
    int n = (int)(abs(d) * .35 + .5);
    if (n < 1) n = 1;
    p->flow = (at + (d > 0 ? n : -n)) / (double)FL_Q;
    g80_redraw(a);
}
static void flow_go(app *p)
{
    flow_feed(p);
    if (p->flow_t) return;
    p->flow_t = g80_timer_add(p->a, FL_TICK, FL_TICK, 0, flow_step, p);
    flow_step(p->a, p);
}
static void flow_report(app *p)         /* on leaving: is the car fast enough? */
{
    if (p->fs.frames) g80_log("surround: cover flow: %d frames, drawing %.1f ms (covers %.1f, waiting for the last frame %.1f, copying %.1f), at most %d ms, %d late, %s", p->fs.frames, p->fs.draw / p->fs.frames, p->fs.blit / p->fs.frames, p->fs.wait / p->fs.frames, p->fs.put / p->fs.frames, p->fs.draw_max, p->fs.late, sr_put_shared() ? "shared" : "not shared");
    memset(&p->fs, 0, sizeof p->fs);
}

/* ---------------------------------------------------------------- Now Playing */
enum { B_BAR = -1, B_PREV, B_PLAY, B_NEXT, B_SHUFFLE, B_REPEAT, B_QUEUE, B_N };
#define NX 500
#define NW 740
#define BAR_Y 348
static void now_btn(int i, double *x, double *y, double *w, double *h) { *w = 112; *h = 112; *x = NX + i * 126; *y = 440; }

/* The SDK's bubble lies at the bottom, on the buttons of Now Playing. Ours is in the middle of the screen, above the
 * song's bar (owner, 2026-12-24); what is under it can still be touched, and the next touch or key takes it away. */
#define SAY_BOTTOM 332
static void bubble_end(g80_app *a, void *ud) { app *p = ud; p->say_t = 0; p->say[0] = 0; g80_redraw(a); }
static void bubble(app *p, const char *what, unsigned ms)
{
    if (p->say_t) g80_timer_cancel(p->a, p->say_t);
    snprintf(p->say, sizeof p->say, "%s", what);
    p->say_t = g80_timer_add(p->a, ms, 0, 0, bubble_end, p);
    g80_redraw(p->a);
}
static void bubble_off(app *p) { if (p->say_t) { g80_timer_cancel(p->a, p->say_t); bubble_end(p->a, p); } }

/* The time bar. Selected: a ring. Winding: thick, a big knob, and the chosen time in large figures above it. */
static void draw_bar(app *p, cairo_t *cr)
{
    double pos = pos_now(p), dur = song_len(p), k = dur > 0 ? pos / dur : 0, full = NW - 12, kx = 7 + k * (NW - 26);
    int wind = p->sk_on, sel = !wind && top(p)->sel == B_BAR;
    double h = wind ? 30 : sel ? 18 : 14, y = BAR_Y + 7 - h / 2, w = kx + h / 2;
    char t[40], u[44];
    if (sel) g80_focus_ring(cr, NX - 16, BAR_Y - 16, full + 32, 46, 23);
    g80_round_rect(cr, NX, y, full, h, h / 2);
    g80_set_color(cr, wind ? 0x4a5563ffu : 0x39424dffu);
    cairo_fill(cr);
    g80_round_rect(cr, NX, y, w < h ? h : w > full ? full : w, h, h / 2);
    g80_set_color(cr, COL_SEL1);
    cairo_fill(cr);
    cairo_arc(cr, NX + kx, BAR_Y + 7, wind ? 26 : 14, 0, 2 * M_PI);
    g80_set_color(cr, G80_COL_TEXT);
    cairo_fill(cr);
    if (wind) {
        cairo_arc(cr, NX + kx, BAR_Y + 7, 14, 0, 2 * M_PI);
        g80_set_color(cr, COL_SEL2);
        cairo_fill(cr);
    }
    mmss(t, sizeof t, pos);
    if (wind) {
        double tw = g80_text_width(cr, G80_FONT_BOLD, 72, t), x = NX + kx - tw / 2;
        g80_text(cr, G80_FONT_BOLD, 72, x < NX ? NX : x > NX + full - tw ? NX + full - tw : x, BAR_Y - 34, G80_COL_TEXT, t);
    } else g80_text(cr, G80_FONT_REGULAR, 30, NX, BAR_Y + 58, G80_COL_TEXT2, t);
    mmss(t, sizeof t, dur - floor(pos));
    snprintf(u, sizeof u, "-%s", t);
    g80_text(cr, G80_FONT_REGULAR, 30, NX + full - g80_text_width(cr, G80_FONT_REGULAR, 30, u), BAR_Y + 58, G80_COL_TEXT2, u);
}

static void draw_now(app *p, cairo_t *cr)
{
    int s = cur_song(p);
    const sr_song *g = s >= 0 ? &p->lib.songs[s] : NULL;
    const sr_album *al = g ? &p->lib.albums[g->album] : NULL;
    char t[120];
    double x, w;
    top_bar(p, cr, "Now Playing");
    draw_cover(p, cr, g ? g->album : -1, 48, TOP + 28, BIG, 110);
    text_cut(cr, G80_FONT_BOLD, 46, NX, 132, NW, G80_COL_TEXT, g ? g->title : p->ps.i < 0 ? "Nothing is playing" : "This song is not here any more");
    if (al) {
        text_cut(cr, G80_FONT_REGULAR, 38, NX, 186, NW, G80_COL_TEXT, al->artist);
        if (al->year) snprintf(t, sizeof t, "%.90s, %d", al->title, al->year); else snprintf(t, sizeof t, "%.100s", al->title);
        text_cut(cr, G80_FONT_REGULAR, 32, NX, 232, NW, G80_COL_TEXT2, t);
    }
    if (p->ps.i >= p->own) snprintf(t, sizeof t, "From the queue");
    else if (p->base && p->ps.i >= p->base) snprintf(t, sizeof t, "Autoplay");
    else if (!p->base && p->own) snprintf(t, sizeof t, "Mix: %s", p->mix[0] ? p->mix : "similar songs");
    else snprintf(t, sizeof t, "%d of %d", p->ps.i + 1, p->base);
    if (!p->sk_on) {                                             /* else the chosen time is there */
        x = NX + text_cut(cr, G80_FONT_REGULAR, 30, NX, 296, 430, G80_COL_TEXT2, t) + 24;
        int fmt = g ? sr_is_dts(g->path) : 0;
        snprintf(t, sizeof t, "%s %s", FMT_NAME[fmt], !strcmp(p->ps.route, "stereo") || p->routes[fmt] == R_STEREO ? "stereo" : "5.1");
        w = g80_text_width(cr, G80_FONT_BOLD, 30, t);
        g80_round_rect(cr, x, 264, w + 28, 44, 8);
        g80_set_color(cr, 0x26303bffu);
        cairo_fill(cr);
        x += 14 + g80_text(cr, G80_FONT_BOLD, 30, x + 14, 296, COL_SEL1, t) + 28;
        if (!strcmp(p->ps.state, "wait")) g80_text(cr, G80_FONT_REGULAR, 30, x, 296, G80_COL_WARN, "Starting...");
    }
    draw_bar(p, cr);
    int nx = active(p) && p->ps.next >= 0 && p->ps.next < p->nq ? p->q[p->ps.next] : -1;
    if (nx >= 0) {
        const sr_song *z = &p->lib.songs[nx];
        x = NX + g80_text(cr, G80_FONT_REGULAR, 30, NX, 598, 0x6d7884ffu, "Next") + 16;
        char u[500];
        snprintf(u, sizeof u, "%s  \xc2\xb7  %s", z->title, p->lib.albums[z->album].artist);
        text_cut(cr, G80_FONT_REGULAR, 30, x, 598, NX + NW - x, G80_COL_TEXT2, whole(u));
    }
    for (int i = 0; i < B_N; i++) {
        double y, h;
        now_btn(i, &x, &y, &w, &h);
        int sel = top(p)->sel == i, on = i == B_SHUFFLE ? p->ps.shuffle : i == B_REPEAT ? p->ps.repeat : p->nup;
        g80_round_rect(cr, x, y, w, h, 14);
        g80_set_color(cr, p->press == i + 1 ? G80_COL_PRESSED : 0x1c2229ffu);
        cairo_fill(cr);
        if (sel) g80_focus_ring(cr, x, y, w, h, 14);
        double cx = x + w / 2, cy = y + h / 2;
        uint32_t c = i >= B_SHUFFLE ? (on ? COL_SEL1 : 0x8794a1ffu) : G80_COL_TEXT;
        if (p->sk_on && i != B_PLAY) c = 0x4a5563ffu;            /* the dial does not reach them now */
        if (i == B_PLAY) play_glyph(cr, cx, cy, 52, playing(p) || !strcmp(p->ps.state, "wait"), c);
        else if (i == B_PREV || i == B_NEXT) {
            double q = i == B_NEXT ? 1 : -1;
            g80_set_color(cr, c);
            for (int j = 0; j < 2; j++) {
                double bx = cx + q * (j ? 2 : -26);
                cairo_move_to(cr, bx, cy - 20); cairo_line_to(cr, bx + q * 26, cy); cairo_line_to(cr, bx, cy + 20); cairo_close_path(cr); cairo_fill(cr);
            }
            cairo_rectangle(cr, q > 0 ? cx + 28 : cx - 34, cy - 20, 6, 40); cairo_fill(cr);
        } else if (i == B_QUEUE) queue_glyph(cr, cx, cy, 58, c);
        else {
            g80_set_color(cr, c);
            cairo_set_line_width(cr, 6);
            if (i == B_SHUFFLE) {
                for (int j = -1; j <= 1; j += 2) {
                    cairo_move_to(cr, cx - 34, cy - j * 15); cairo_line_to(cr, cx - 16, cy - j * 15);
                    cairo_line_to(cr, cx + 8, cy + j * 15); cairo_line_to(cr, cx + 22, cy + j * 15); cairo_stroke(cr);
                    cairo_move_to(cr, cx + 20, cy + j * 15 - 11); cairo_line_to(cr, cx + 37, cy + j * 15); cairo_line_to(cr, cx + 20, cy + j * 15 + 11); cairo_fill(cr);
                }
            } else {
                g80_round_rect(cr, cx - 32, cy - 18, 64, 36, 16);
                cairo_stroke(cr);
                cairo_move_to(cr, cx - 4, cy - 31); cairo_line_to(cr, cx + 14, cy - 18); cairo_line_to(cr, cx - 4, cy - 5); cairo_fill(cr);
                if (p->ps.repeat == 2) {
                    cairo_arc(cr, cx + 32, cy + 16, 17, 0, 2 * M_PI); cairo_fill(cr);
                    g80_text(cr, G80_FONT_BOLD, 28, cx + 25, cy + 26, 0x000000ffu, "1");
                }
            }
        }
    }
}

/* ---------------------------------------------------------------- the queue: a song on the left, what to do with it on the right */
enum { Q_PLAY, Q_TOP, Q_UP, Q_DOWN, Q_DROP, Q_CLEAR, Q_N };
static void qu_btn(int i, double *x, double *y, double *w, double *h)
{
    static const signed char LINE[] = { 0, 1, 2, 2, 3, 4 };
    int half = i == Q_UP || i == Q_DOWN;
    *x = QU_LW + 20 + (i == Q_DOWN ? 226 : 0); *y = TOP + 16 + LINE[i] * 106;
    *w = half ? 214 : 440; *h = 94;
}
static int qu_can(const app *p, int i)
{
    int k = p->st[p->depth].sel;
    return p->nup && (i == Q_TOP || i == Q_UP ? k > 0 : i == Q_DOWN ? k < p->nup - 1 : 1);
}
static int qu_hit(const app *p, int x, int y)
{
    for (int i = 0; i < Q_N; i++) {
        double bx, by, bw, bh;
        qu_btn(i, &bx, &by, &bw, &bh);
        if (qu_can(p, i) && x >= bx && x < bx + bw && y >= by && y < by + bh) return i + 1;
    }
    return 0;
}

static void draw_queue(app *p, cairo_t *cr)
{
    static const char *const T[] = { "Play Now", "Move to Top", "Up", "Down", "Remove", "Clear All" };
    if (!p->nup) {
        g80_text_box(cr, G80_FONT_REGULAR, 38, 30, 140, TOP, W - 280, H - TOP, G80_ALIGN_CENTER, G80_COL_TEXT2,
                     "The queue is empty.\nTouch + beside a song, or tilt the dial to the right on it:\nit plays after the current song.");
        return;
    }
    draw_list(p, cr);
    for (int i = 0; i < Q_N; i++) {
        double x, y, w, h;
        int can = qu_can(p, i), sure = i == Q_CLEAR && p->sure;
        char t[40];
        qu_btn(i, &x, &y, &w, &h);
        snprintf(t, sizeof t, "%s", T[i]);
        if (sure) snprintf(t, sizeof t, "Clear the queue?");
        g80_round_rect(cr, x, y, w, h, 14);
        g80_set_color(cr, p->press == i + 1 ? G80_COL_PRESSED : sure ? 0x8a4b00ffu : can ? 0x232a33ffu : 0x12161cffu);
        cairo_fill(cr);
        if (p->qu_zone && p->qu_sel == i) g80_focus_ring(cr, x, y, w, h, 14);
        uint32_t c = can ? G80_COL_TEXT : 0x59636effu;
        double tw = g80_text_width(cr, G80_FONT_BOLD, 36, t), arrow = i == Q_UP || i == Q_DOWN ? 42 : 0, tx = x + (w - tw - arrow) / 2;
        if (arrow) {
            double d = i == Q_UP ? -1 : 1, cy = y + h / 2;
            g80_set_color(cr, c);
            cairo_move_to(cr, tx, cy - d * 10); cairo_line_to(cr, tx + 28, cy - d * 10); cairo_line_to(cr, tx + 14, cy + d * 12);
            cairo_close_path(cr);
            cairo_fill(cr);
        }
        g80_text(cr, G80_FONT_BOLD, 36, tx + arrow, y + h / 2 + 13, c, t);
    }
}

/* ---------------------------------------------------------------- the sound check */
static const char *const SPK[6] = { "Front left", "Front right", "Center", "Bass", "Rear left", "Rear right" };

static int check_buttons(app *p, g80_button *b)
{
    static const char *const L0[] = { "Start" }, *const L1[] = { "Loud noise: stop" },
        *const L2[] = { "The names, all around me", "Loud noise", "Nothing" }, *const L3[] = { "Done" };
    const char *const *l = p->ck_step == 0 ? L0 : p->ck_step == 1 ? L1 : p->ck_step == 2 ? L2 : L3;
    int n = p->ck_step == 2 ? 3 : 1;
    if (p->ck_step == 2 && p->ck_route == R_STEREO) l = (const char *const[]){ "The names", "Loud noise", "Nothing" };
    static const char *keep[3];
    for (int i = 0; i < n; i++) {
        keep[i] = l[i];
        memset(&b[i], 0, sizeof b[i]);
        b[i].w = n == 1 ? 520 : 760; b[i].h = 108;
        b[i].x = (W - b[i].w) / 2; b[i].y = n == 1 ? 480 : 236 + i * 126;
        b[i].label = keep[i];
        b[i].focused = top(p)->sel == i;
        b[i].pressed = p->press == i + 1;
    }
    return n;
}

static void center(cairo_t *cr, g80_font f, double px, double y, uint32_t c, const char *s)
{
    g80_text(cr, f, px, (W - g80_text_width(cr, f, px, s)) / 2, y, c, s);
}

static void draw_check(app *p, cairo_t *cr)
{
    char t[120];
    snprintf(t, sizeof t, "Sound check: %s", FMT_NAME[p->ck_fmt]);
    top_bar(p, cr, t);
    if (p->ck_step < 3) { snprintf(t, sizeof t, "Step %d of 3", p->ck_step + 1); center(cr, G80_FONT_REGULAR, 30, 122, G80_COL_TEXT2, t); }
    if (p->ck_step == 0) {
        center(cr, G80_FONT_BOLD, 60, 236, G80_COL_TEXT, "Turn the volume low");
        center(cr, G80_FONT_REGULAR, 34, 310, G80_COL_TEXT2, "Then listen: each speaker says its name.");
        center(cr, G80_FONT_REGULAR, 34, 360, G80_COL_TEXT2, p->ck_route == R_STEREO ? "This time in stereo." :
               "Data the amplifier cannot read would be loud noise.");
    } else if (p->ck_step == 1) {
        int run = !strcmp(p->ps.state, "check");
        int k = run ? (int)(pos_now(p) / 1.3) : -1;
        center(cr, G80_FONT_BOLD, 60, 196, G80_COL_TEXT, run ? k >= 0 && k < 6 ? SPK[k] : "Listen" : "Starting...");
        static const double X[6] = { -190, 190, 0, 0, -190, 190 }, Y[6] = { 262, 262, 246, 396, 396, 396 };
        g80_round_rect(cr, W / 2 - 110, 290, 220, 150, 40);
        g80_set_color(cr, 0x39424dffu);
        cairo_set_line_width(cr, 5);
        cairo_stroke(cr);
        for (int i = 0; i < 6; i++) {
            cairo_arc(cr, W / 2 + X[i], Y[i], i == k ? 32 : 22, 0, 2 * M_PI);
            g80_set_color(cr, i == k ? COL_SEL1 : 0x39424dffu);
            cairo_fill(cr);
        }
    } else if (p->ck_step == 2) center(cr, G80_FONT_BOLD, 52, 196, G80_COL_TEXT, "What did you hear?");
    else {
        int r = p->routes[p->ck_fmt];
        center(cr, G80_FONT_BOLD, 60, 236, r ? G80_COL_OK : G80_COL_WARN, r == R_STEREO ? "Stereo works" : r ? "Surround works" : "No sound");
        center(cr, G80_FONT_REGULAR, 34, 310, G80_COL_TEXT2, r == R_STEREO ? "The amplifier does not decode this format, so the car mixes it down." :
               r ? "This format plays in 5.1 from now on." : "Select another car source, then run the check again.");
    }
    g80_button b[3];
    int n = check_buttons(p, b);
    for (int i = 0; i < n; i++) g80_button_draw(cr, &b[i], 38);
}

/* ---------------------------------------------------------------- Search (navi-style: results left, keyboard right) */
enum { K_CHAR, K_BS, K_SYM, K_SPACE, K_GO, K_CLEAR };
typedef struct { double x, y, w, h; int kind; char ch; const char *label; int disabled; } kb_key;

static int search_keys(const app *p, kb_key *k)
{
    static const char *const R0[2] = { "QWERTYUIOP", "1234567890" };
    static const char *const R1[2] = { "ASDFGHJKL",  "-/:&'.,!?"  };
    static const char *const R2[2] = { "ZXCVBNM",    "()\"+#*="   };
    int n = 0, sym = p->sr_sym ? 1 : 0;
    const double kw = 68, step = kw + SR_KX_GAP;
    for (int i = 0; R0[sym][i]; i++)
        k[n++] = (kb_key){ SR_IN_X + 1 + i * step, SR_KB_Y, kw, SR_KH, K_CHAR, R0[sym][i], NULL, 0 };
    for (int i = 0; R1[sym][i]; i++)
        k[n++] = (kb_key){ SR_IN_X + 38 + i * step, SR_KB_Y + (SR_KH + SR_KG), kw, SR_KH, K_CHAR, R1[sym][i], NULL, 0 };
    for (int i = 0; R2[sym][i]; i++)
        k[n++] = (kb_key){ SR_IN_X + 74 + i * step, SR_KB_Y + 2 * (SR_KH + SR_KG), kw, SR_KH, K_CHAR, R2[sym][i], NULL, 0 };
    k[n++] = (kb_key){ SR_IN_X + 592, SR_KB_Y + 2 * (SR_KH + SR_KG), 144, SR_KH, K_BS, 0, NULL, !p->sr_q[0] };
    double r3y = SR_KB_Y + 3 * (SR_KH + SR_KG);
    k[n++] = (kb_key){ SR_IN_X, r3y, 136, SR_KH, K_SYM, 0, sym ? "ABC" : "123", 0 };
    k[n++] = (kb_key){ SR_IN_X + 142, r3y, 408, SR_KH, K_SPACE, ' ', "Space", 0 };
    k[n++] = (kb_key){ SR_IN_X + 556, r3y, 180, SR_KH, K_GO, 0, "Results", !p->sr_nres };
    if (p->sr_q[0])
        k[n++] = (kb_key){ SR_IN_X + SR_IN_W - SR_IN_H, SR_IN_Y, SR_IN_H, SR_IN_H, K_CLEAR, 0, NULL, 0 };
    return n;
}

static int kb_hit(const app *p, int x, int y)
{
    kb_key k[32];
    int n = search_keys(p, k);
    for (int i = 0; i < n; i++)
        if (!k[i].disabled && x >= k[i].x && x < k[i].x + k[i].w && y >= k[i].y && y < k[i].y + k[i].h) return i + 1;
    return 0;
}

static void draw_search(app *p, cairo_t *cr)
{
    char t[80];
    if (!p->sr_q[0])
        g80_text_box(cr, G80_FONT_REGULAR, 32, 30, 32, TOP, SR_LW - 64, H - TOP, G80_ALIGN_CENTER, G80_COL_TEXT2,
                     "Type to search\nartists, albums, or songs");
    else if (!p->sr_nres)
        g80_text_box(cr, G80_FONT_BOLD, 34, 30, 32, TOP, SR_LW - 64, H - TOP, G80_ALIGN_CENTER, G80_COL_TEXT2,
                     "No matches");
    else
        draw_list(p, cr);
    /* vertical divider between results and keyboard */
    g80_set_color(cr, 0x2b3037ffu);
    cairo_rectangle(cr, SR_LW, TOP, 2, H - TOP);
    cairo_fill(cr);
    /* input box */
    g80_round_rect(cr, SR_IN_X, SR_IN_Y, SR_IN_W, SR_IN_H, 12);
    g80_set_color(cr, 0x14181effu);
    cairo_fill_preserve(cr);
    g80_set_color(cr, 0x3b4450ffu);
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);
    /* magnifying glass */
    double gx = SR_IN_X + 32, gy = SR_IN_Y + SR_IN_H / 2;
    g80_set_color(cr, G80_COL_TEXT2);
    cairo_set_line_width(cr, 4);
    cairo_arc(cr, gx - 3, gy - 3, 11, 0, 2 * M_PI);
    cairo_stroke(cr);
    cairo_move_to(cr, gx + 5, gy + 5);
    cairo_line_to(cr, gx + 14, gy + 14);
    cairo_stroke(cr);
    /* typed query (right-aligned inside clip if long) + cursor */
    double tx = SR_IN_X + 64, tw = SR_IN_W - 64 - (p->sr_q[0] ? SR_IN_H + 8 : 20);
    cairo_save(cr);
    cairo_rectangle(cr, tx, SR_IN_Y + 4, tw, SR_IN_H - 8);
    cairo_clip(cr);
    if (!p->sr_q[0]) {
        g80_text(cr, G80_FONT_REGULAR, 32, tx, SR_IN_Y + 52, 0x6d7884ffu, "Search music");
        g80_set_color(cr, COL_SEL1);
        cairo_rectangle(cr, tx, SR_IN_Y + 18, 3, 46);
        cairo_fill(cr);
    } else {
        double w = g80_text_width(cr, G80_FONT_BOLD, 36, p->sr_q);
        double dx = w + 10 > tw ? tx + tw - w - 10 : tx;
        g80_text(cr, G80_FONT_BOLD, 36, dx, SR_IN_Y + 54, G80_COL_TEXT, p->sr_q);
        g80_set_color(cr, COL_SEL1);
        cairo_rectangle(cr, dx + w + 4, SR_IN_Y + 18, 3, 46);
        cairo_fill(cr);
    }
    cairo_restore(cr);
    /* keys */
    kb_key k[32];
    int n = search_keys(p, k);
    for (int i = 0; i < n; i++) {
        const kb_key *b = &k[i];
        int pr = p->press == i + 1, foc = p->kb_zone && p->kb_sel == i && !b->disabled;
        if (b->kind == K_CLEAR) {
            double cx = b->x + b->w / 2, cy = b->y + b->h / 2;
            cairo_arc(cr, cx, cy, 22, 0, 2 * M_PI);
            g80_set_color(cr, pr ? G80_COL_PRESSED : foc ? 0x1b5fc4ffu : 0x39424dffu);
            cairo_fill(cr);
            if (foc) g80_focus_ring(cr, b->x + 6, b->y + 6, b->w - 12, b->h - 12, 12);
            g80_set_color(cr, G80_COL_TEXT);
            cairo_set_line_width(cr, 4);
            cairo_move_to(cr, cx - 8, cy - 8); cairo_line_to(cr, cx + 8, cy + 8);
            cairo_move_to(cr, cx + 8, cy - 8); cairo_line_to(cr, cx - 8, cy + 8);
            cairo_stroke(cr);
            continue;
        }
        g80_round_rect(cr, b->x, b->y, b->w, b->h, 10);
        if (foc && !pr) {      /* the key under the dial is as blue as a selected line */
            cairo_pattern_t *g = cairo_pattern_create_linear(0, b->y, 0, b->y + b->h);
            cairo_pattern_add_color_stop_rgb(g, 0, .25, .56, .94);
            cairo_pattern_add_color_stop_rgb(g, 1, .10, .37, .77);
            cairo_set_source(cr, g);
            cairo_fill(cr);
            cairo_pattern_destroy(g);
        } else {
            uint32_t fill = pr ? G80_COL_PRESSED : b->kind == K_CHAR ? 0x252b33ffu : b->disabled ? 0x15191fffu : 0x1b2027ffu;
            g80_set_color(cr, fill);
            cairo_fill_preserve(cr);
            g80_set_color(cr, b->kind == K_CHAR ? 0x3a434fffu : 0x2f3742ffu);
            cairo_set_line_width(cr, 1.5);
            cairo_stroke(cr);
        }
        if (foc) g80_focus_ring(cr, b->x, b->y, b->w, b->h, 10);
        double cx = b->x + b->w / 2, cy = b->y + b->h / 2;
        if (b->kind == K_BS) {
            g80_set_color(cr, b->disabled ? 0x59636effu : G80_COL_TEXT);
            cairo_set_line_width(cr, 4);
            cairo_move_to(cr, cx - 24, cy);
            cairo_line_to(cr, cx - 9, cy - 16);
            cairo_line_to(cr, cx + 22, cy - 16);
            cairo_line_to(cr, cx + 22, cy + 16);
            cairo_line_to(cr, cx - 9, cy + 16);
            cairo_close_path(cr);
            cairo_stroke(cr);
            cairo_move_to(cr, cx - 1, cy - 7); cairo_line_to(cr, cx + 13, cy + 7);
            cairo_move_to(cr, cx + 13, cy - 7); cairo_line_to(cr, cx - 1, cy + 7);
            cairo_stroke(cr);
        } else if (b->kind == K_CHAR) {
            char s[2] = { b->ch, 0 };
            double lw = g80_text_width(cr, G80_FONT_BOLD, 38, s);
            g80_text(cr, G80_FONT_BOLD, 38, cx - lw / 2, cy + 14, G80_COL_TEXT, s);
        } else {
            g80_font f = b->kind == K_SPACE ? G80_FONT_REGULAR : G80_FONT_BOLD;
            uint32_t col = b->disabled ? 0x59636effu : b->kind == K_GO && !foc ? 0x6fb0ffffu : G80_COL_TEXT;
            double lw = g80_text_width(cr, f, 30, b->label);
            g80_text(cr, f, 30, cx - lw / 2, cy + 11, col, b->label);
        }
    }
    top_bar(p, cr, "Search");
    if (p->sr_q[0]) {
        if (!p->sr_nres) snprintf(t, sizeof t, "No results");
        else snprintf(t, sizeof t, "%d result%s", p->sr_nres, p->sr_nres == 1 ? "" : "s");
        g80_text(cr, G80_FONT_REGULAR, 30, 24, 47, G80_COL_TEXT2, t);
    }
}

/* ---------------------------------------------------------------- suggestions */
static sr_suggest *engine(app *p)
{
    if (!p->sg && p->lib.nalbums) {
        double t = wall_ms();
        p->sg = sr_suggest_new(&p->lib);
        if (p->taste.never) sr_suggest_taste(p->sg, &p->taste);
        g80_log("surround: suggestions: %d albums compared in %.0f ms", p->lib.nalbums, wall_ms() - t);
    }
    return p->sg;
}

static void compute_suggest(app *p, int arg)
{
    sr_suggest *sg = engine(p);
    int n = 0, cs = active(p) ? cur_song(p) : -1;
    p->rec_arg = arg;
    p->rec_you = 0;
    if (arg >= 0) n = sr_suggest_similar(sg, arg, p->rec, RECS);
    else if (arg <= SG_YEARS(0)) n = sr_suggest_decade(sg, (SG_YEARS(0) - arg) * 10, p->rec, RECS);
    else if (arg <= SG_GENRE(0)) {
        int v = arg <= SG_VIBE(0);
        const char *t = v ? sr_vibe_name(SG_VIBE(0) - arg) : sr_genre_name(SG_GENRE(0) - arg);
        if (t) n = sr_suggest_tags(sg, &t, !v, &t, v, p->rec, RECS);
    } else if (arg <= SG_MOOD(0)) n = sr_suggest_mood(sg, SG_MOOD(0) - arg, p->rec, RECS);
    else {
        n = sr_suggest_for_you(sg, cs >= 0 ? p->lib.songs[cs].album : -1, p->rec, RECS);
        p->rec_you = n > 0;
        if (!n) n = sr_suggest_mood(sg, 2, p->rec, RECS);       /* nothing is known yet: what sounds best */
        if (!n) n = sr_suggest_any(sg, (unsigned)g80_now_ms(p->a), p->rec, RECS);
    }
    p->nrec = n;
}

/* the title of such a screen; also the name of its mix */
static void sg_title(const app *p, int arg, char *t, size_t len)
{
    char b[48];
    if (arg >= 0) snprintf(t, len, "Like %.200s", arg < p->lib.nalbums ? p->lib.albums[arg].title : "");
    else if (arg <= SG_YEARS(0)) snprintf(t, len, "The %ds", (SG_YEARS(0) - arg) * 10);
    else if (arg <= SG_GENRE(0)) {
        const char *g = arg <= SG_VIBE(0) ? sr_vibe_name(SG_VIBE(0) - arg) : sr_genre_name(SG_GENRE(0) - arg);
        snprintf(t, len, "%s", g ? sr_tag_label(g, b, sizeof b) : "Suggestions");
    } else if (arg <= SG_MOOD(0)) snprintf(t, len, "%s", sr_mood_get(SG_MOOD(0) - arg) ? sr_mood_get(SG_MOOD(0) - arg)->name : "Mood");
    else snprintf(t, len, "For You");
    whole(t);
}

/* another screen of suggestions came to the top: its albums, not those of the one before */
static void sg_fresh(app *p)
{
    screen *s = top(p);
    if (s->type != S_SUGGEST || p->rec_arg == s->arg) return;
    compute_suggest(p, s->arg);
    if (s->sel >= p->nrec) s->sel = p->nrec - 1;
    if (!p->nrec) s->sel = -sg_buttons(s);
}

static void sg_btn(int i, double *y) { *y = SG_BY + i * (SG_BH + SG_BGAP); }
static int sg_hit(const screen *s, int x, int y)
{
    for (int i = 0; i < sg_buttons(s); i++) { double by; sg_btn(i, &by); if (x >= 32 && x < 408 && y >= by && y < by + SG_BH) return i + 1; }
    return 0;
}

/* a mix is shown by its first four covers; put together once, and again when one of the big pictures has come */
static void draw_mix_cover(app *p, cairo_t *cr, double x, double y, double s)
{
    int al[4], big = 0;
    if (p->nrec < 4) { draw_cover(p, cr, p->rec[0].album, x, y, s, 0); return; }
    for (int i = 0; i < 4; i++) { al[i] = p->rec[i].album; big |= (cover(p, al[i], 1) != NULL || p->art[al[i]].big_no) << i; }
    if (!p->mix_s || big != p->mix_big || memcmp(al, p->mix_al, sizeof al)) {
        if (p->mix_s) cairo_surface_destroy(p->mix_s);
        p->mix_s = cairo_surface_create_similar(cairo_get_target(cr), CAIRO_CONTENT_COLOR, (int)s, (int)s);
        cairo_t *c = cairo_create(p->mix_s);
        for (int i = 0; i < 4; i++) draw_cover(p, c, al[i], i % 2 * (s / 2), i / 2 * (s / 2), s / 2, 0);
        cairo_destroy(c);
        memcpy(p->mix_al, al, sizeof al);
        p->mix_big = big;
    }
    cairo_set_source_surface(cr, p->mix_s, x, y);
    cairo_paint(cr);
}

static void draw_suggest(app *p, cairo_t *cr)
{
    screen *s = top(p);
    char title[128], cap[128] = "";
    sg_fresh(p);
    sg_title(p, s->arg, title, sizeof title);
    if (p->nrec) {
        draw_list(p, cr);
        if (s->sel < 0 || s->sel >= p->nrec) draw_mix_cover(p, cr, 70, TOP + 16, 300);
        else draw_cover(p, cr, p->rec[s->sel].album, 70, TOP + 16, 300, 0);
    } else g80_text_box(cr, G80_FONT_REGULAR, 34, 28, 460, TOP, W - 490, H - TOP, G80_ALIGN_CENTER, G80_COL_TEXT2,
                        "Nothing like that on this card.\nTry another mood.");
    if (s->arg >= 0) snprintf(cap, sizeof cap, "%.110s", p->lib.albums[s->arg].artist);
    else if (s->arg == SG_YOU) snprintf(cap, sizeof cap, "%s", p->rec_you ? "From what you listen to" : "Good to begin with");
    else if (s->arg <= SG_MOOD(0) && s->arg > SG_GENRE(0)) snprintf(cap, sizeof cap, "%d albums for the mood", p->nrec);
    else snprintf(cap, sizeof cap, "%d album%s", p->nrec, p->nrec == 1 ? "" : "s");
    whole(cap);
    double cw = g80_text_width(cr, G80_FONT_REGULAR, 28, cap);
    if (cw > 380) cw = 380;
    text_cut(cr, G80_FONT_REGULAR, 28, 220 - cw / 2, TOP + 350, 384, G80_COL_TEXT2, cap);
    for (int i = 0, n = sg_buttons(s); i < n; i++) {
        double y;
        int foc = s->sel == i - n, can = i || p->nrec;
        const char *t = i ? "Moods" : "Play Mix";
        sg_btn(i, &y);
        g80_round_rect(cr, 32, y, 376, SG_BH, 14);
        g80_set_color(cr, p->press == i + 1 ? G80_COL_PRESSED : !can ? 0x12161cffu : i ? 0x232a33ffu : COL_SEL2);
        cairo_fill(cr);
        if (foc) g80_focus_ring(cr, 32, y, 376, SG_BH, 14);
        double tw = g80_text_width(cr, G80_FONT_BOLD, 36, t), x = 220 - (tw + (i ? 0 : 54)) / 2;
        if (!i) play_glyph(cr, x + 16, y + SG_BH / 2, 34, 0, can ? G80_COL_TEXT : 0x59636effu);
        g80_text(cr, G80_FONT_BOLD, 36, x + (i ? 0 : 54), y + SG_BH / 2 + 13, can ? G80_COL_TEXT : 0x59636effu, t);
    }
    top_bar(p, cr, title);
}

static void mood_rect(int i, double *x, double *y, double *w, double *h)
{
    int col = i % 2, row = i / 2;
    *w = 604; *h = 118;
    *x = 24 + col * 628;
    *y = TOP + 22 + row * 134;
}

static int mood_hit(int x, int y)
{
    for (int i = 0; i < sr_mood_count(); i++) {
        double bx, by, bw, bh;
        mood_rect(i, &bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh) return i + 1;
    }
    return 0;
}

static void draw_moods(app *p, cairo_t *cr)
{
    int sel = top(p)->sel;
    for (int i = 0; i < sr_mood_count(); i++) {
        const sr_mood *m = sr_mood_get(i);
        double x, y, w, h;
        mood_rect(i, &x, &y, &w, &h);
        g80_round_rect(cr, x, y, w, h, 16);
        if (p->press == i + 1) { g80_set_color(cr, G80_COL_PRESSED); cairo_fill(cr); }
        else if (i == sel) {
            cairo_pattern_t *g = cairo_pattern_create_linear(0, y, 0, y + h);
            cairo_pattern_add_color_stop_rgb(g, 0, .25, .56, .94);
            cairo_pattern_add_color_stop_rgb(g, 1, .10, .37, .77);
            cairo_set_source(cr, g);
            cairo_fill(cr);
            cairo_pattern_destroy(g);
        } else {
            g80_set_color(cr, 0x1c2229ffu);
            cairo_fill_preserve(cr);
            g80_set_color(cr, 0x313944ffu);
            cairo_set_line_width(cr, 2);
            cairo_stroke(cr);
        }
        if (i == sel) g80_focus_ring(cr, x, y, w, h, 16);
        g80_text(cr, G80_FONT_BOLD, 38, x + 32, y + 54, G80_COL_TEXT, m->name);
        g80_text(cr, G80_FONT_REGULAR, 26, x + 32, y + 92, i == sel ? G80_COL_TEXT : G80_COL_TEXT2, m->subtitle);
        g80_set_color(cr, i == sel ? G80_COL_TEXT : 0x6d7884ffu);
        cairo_set_line_width(cr, 5);
        cairo_move_to(cr, x + w - 42, y + h / 2 - 14);
        cairo_line_to(cr, x + w - 28, y + h / 2);
        cairo_line_to(cr, x + w - 42, y + h / 2 + 14);
        cairo_stroke(cr);
    }
}

/* ---------------------------------------------------------------- the side menu, as the factory's sound sources have it */
enum { MI_SOUND, MI_MIN, MI_NOW, MI_ALBUM, MI_SHUFFLE, MI_REPEAT, MI_RESUME, MI_CHECK, MI_STOP, MI_ADD, MI_LIKE, MI_AUTO, MI_JUKE,
       ML_BACK, ML_MIX, ML_ALBUMS, ML_GENRE, ML_VIBE, ML_YEARS, ML_ARTIST, ML_NEVER };
#define MN_W 600
#define MN_ROW ((H - TOP) / 8)   /* all lines at once */

/* the album that the side menu's Jukebox line is about, -1: none */
static int juke_album(const app *p)
{
    const screen *s = &p->st[p->depth];
    int t = s->type, al = -1;
    if (p->jk_up && (t == S_TRACKS || t == S_ALBUMS || t == S_NEW || t == S_ARTIST || t == S_SUGGEST || t == S_FLOW || t == S_JUKE)) al = album_of_sel(p, s, s->sel);
    return al >= 0 && juke_state(p, al) != J_GOES ? al : -1;
}

static void menu_items(app *p)
{
    int n = 0, *it = p->menu_it, first;
    if (p->menu == 2) {                                 /* "More Like This": only what leads somewhere */
        const sr_album *a = &p->lib.albums[p->more_al];
        int g, v;
        sr_suggest_facets(p->sg, p->more_al, &g, &v);
        it[n++] = ML_BACK; it[n++] = ML_MIX; it[n++] = ML_ALBUMS;
        if (g >= 0) it[n++] = ML_GENRE;
        if (v >= 0) it[n++] = ML_VIBE;
        if (a->year >= 1900) it[n++] = ML_YEARS;
        if (p->lib.artists[a->by].n > 1 && strcmp(a->artist, "Unknown artist")) it[n++] = ML_ARTIST;
        it[n++] = ML_NEVER;
    } else {
        int stop = active(p);                           /* its line is kept free: nothing may push "Stop Music" out */
        it[n++] = MI_MIN;
        it[n++] = MI_SOUND;
        if (!(top(p)->type == S_SEARCH && p->kb_zone) && songs_of(p, top(p), top(p)->sel, &first)) it[n++] = MI_ADD;       /* what is selected */
        if (top(p)->type == S_NOW) { if (cur_song(p) >= 0) it[n++] = MI_ALBUM; } else if (p->ps.i >= 0) it[n++] = MI_NOW;
        if (p->lib.nalbums > 1 && album_of_sel(p, top(p), top(p)->sel) >= 0) it[n++] = MI_LIKE;
        if (juke_album(p) >= 0) it[n++] = MI_JUKE;
        if (p->nq) { it[n++] = MI_SHUFFLE; if (n + stop < 8) it[n++] = MI_REPEAT; }     /* both are buttons of Now Playing, too */
        static const int MORE[] = { MI_AUTO, MI_RESUME, MI_CHECK };             /* as far as there is room: they are in Settings, too */
        for (int i = 0; i < 3 && n + stop < 8; i++) if (MORE[i] != MI_AUTO || p->lib.nalbums > 1) it[n++] = MORE[i];
        if (stop) it[n++] = MI_STOP;
    }
    p->menu_n = n;
    if (p->menu_sel >= n) p->menu_sel = n - 1;
}

static void menu_label(const app *p, int it, char *t, size_t len)
{
    static const char *const T[] = { "Sound Settings", "Minimize", "Now Playing", "Go to Album", "Shuffle", "Repeat", "Resume Playback", "Sound Check", "Stop Music",
                                     "Add to Queue", "More Like This", "Autoplay", "", "", "Play Similar Songs", "Similar Albums" };
    int first = 0, g, v;
    char b[48];
    if (it == MI_ADD) {
        int n = songs_of(p, &p->st[p->depth], p->st[p->depth].sel, &first);
        snprintf(t, len, "%s", n && all_queued(p, first, n) ? "Remove from Queue" : T[it]);
        return;
    }
    if (it == MI_JUKE) {
        int al = juke_album(p), j = al < 0 ? J_NO : juke_state(p, al);
        snprintf(t, len, "%s", j == J_STORES || j == J_WAITS ? "Cancel Storing" : j == J_NO ? "Store in Jukebox" : p->sure ? "Not on This Card. Sure?" : "Remove from Jukebox");
        return;
    }
    if (it < ML_BACK || it == ML_MIX || it == ML_ALBUMS) { snprintf(t, len, "%s", T[it]); return; }
    const sr_album *a = &p->lib.albums[p->more_al];
    switch (it) {
    case ML_BACK: snprintf(t, len, "%s", p->more_song >= 0 ? p->lib.songs[p->more_song].title : a->title); break;
    case ML_GENRE: case ML_VIBE:
        sr_suggest_facets(p->sg, p->more_al, &g, &v);
        snprintf(t, len, it == ML_GENRE ? "More %s" : "Mood: %s", sr_tag_label(it == ML_GENRE ? sr_genre_name(g) : sr_vibe_name(v), b, sizeof b));
        break;
    case ML_YEARS: snprintf(t, len, "More from the %ds", a->year / 10 * 10); break;
    case ML_ARTIST: snprintf(t, len, "More by %s", a->artist); break;
    default: snprintf(t, len, "Never Suggest This Album"); break;
    }
}

static void draw_menu(app *p, cairo_t *cr)
{
    static const char *const REP[] = { "Off", "All", "One Song" };
    double x = W - MN_W;
    menu_items(p);
    g80_set_color(cr, 0x000000a0u);
    cairo_rectangle(cr, 0, TOP, x, H - TOP);
    cairo_fill(cr);
    g80_set_color(cr, 0x12161cffu);
    cairo_rectangle(cr, x, TOP, MN_W, H - TOP);
    cairo_fill(cr);
    g80_set_color(cr, COL_SEL1);
    cairo_rectangle(cr, x, TOP, 3, H - TOP);
    cairo_fill(cr);
    for (int i = 0; i < p->menu_n; i++) {
        double y = TOP + i * MN_ROW, rx = W - 36;
        int it = p->menu_it[i], sel = i == p->menu_sel;
        int box = it == MI_SHUFFLE ? 1 + !!p->ps.shuffle : it == MI_RESUME ? 1 + p->resume : it == MI_AUTO ? 1 + p->autoplay :
                  it == ML_NEVER ? 1 + (p->taste.never && p->taste.never[p->more_al]) : 0;
        char t[300];
        if (p->press == P_ITEM + i) { g80_set_color(cr, G80_COL_PRESSED); cairo_rectangle(cr, x + 3, y, MN_W - 3, MN_ROW - 1); cairo_fill(cr); }
        else if (sel) sel_bar(cr, x + 3, y, MN_W - 3, MN_ROW - 1);
        else if (it == ML_BACK) { g80_set_color(cr, 0x1c2229ffu); cairo_rectangle(cr, x + 3, y, MN_W - 3, MN_ROW - 1); cairo_fill(cr); }
        g80_set_color(cr, 0x2b3037ffu);
        cairo_rectangle(cr, x + 3, y + MN_ROW - 1, MN_W - 3, 1);
        cairo_fill(cr);
        menu_label(p, it, t, sizeof t);
        if (it == ML_BACK) {                            /* whose page this is, and the way back */
            g80_set_color(cr, G80_COL_TEXT);
            cairo_set_line_width(cr, 5);
            cairo_move_to(cr, x + 50, y + MN_ROW / 2 - 14); cairo_line_to(cr, x + 36, y + MN_ROW / 2); cairo_line_to(cr, x + 50, y + MN_ROW / 2 + 14);
            cairo_stroke(cr);
            text_cut(cr, G80_FONT_REGULAR, 32, x + 76, y + MN_ROW / 2 + 11, MN_W - 110, sel ? G80_COL_TEXT : G80_COL_TEXT2, t);
            continue;
        }
        text_cut(cr, G80_FONT_BOLD, 36, x + 36, y + MN_ROW / 2 + 12, MN_W - (it == MI_REPEAT ? 240 : 120), G80_COL_TEXT, t);
        if (box) tick_box(cr, rx - 40, y + MN_ROW / 2 - 20, box == 2, sel);
        else if (it == MI_REPEAT) {
            const char *v = REP[p->ps.repeat < 0 || p->ps.repeat > 2 ? 0 : p->ps.repeat];
            g80_text(cr, G80_FONT_REGULAR, 32, rx - g80_text_width(cr, G80_FONT_REGULAR, 32, v), y + MN_ROW / 2 + 11, sel ? G80_COL_TEXT : G80_COL_TEXT2, v);
        } else if (it != MI_STOP && it != MI_MIN && it != MI_ADD && it != MI_JUKE && it != ML_MIX) {
            g80_set_color(cr, sel ? G80_COL_TEXT : 0x6d7884ffu);
            cairo_set_line_width(cr, 5);
            cairo_move_to(cr, rx - 14, y + MN_ROW / 2 - 14); cairo_line_to(cr, rx, y + MN_ROW / 2); cairo_line_to(cr, rx - 14, y + MN_ROW / 2 + 14);
            cairo_stroke(cr);
        }
    }
}

/* ---------------------------------------------------------------- the whole screen */
static void draw(g80_app *a, cairo_t *cr, void *ud)
{
    app *p = ud;
    (void)a;
    screen *s = top(p);
    g80_set_color(cr, COL_BG);
    cairo_paint(cr);
    p->want_big = p->want_small = -1;
    switch (s->type) {
    case S_MAIN: {
        draw_list(p, cr);
        int al = cur_song(p) >= 0 ? p->lib.songs[cur_song(p)].album : p->lib.nalbums ? p->show % p->lib.nalbums : -1;
        if (al >= 0) draw_cover(p, cr, al, 760, TOP + 40, BIG, 100);
        else g80_text_box(cr, G80_FONT_REGULAR, 36, 30, 680, 160, 560, 360, G80_ALIGN_CENTER, G80_COL_TEXT2,
                          "No music on this card.\nPut albums in its folder Surround.");
        top_bar(p, cr, "Surround");
        break;
    }
    case S_SEARCH: draw_search(p, cr); break;
    case S_FLOW: draw_flow(p, cr); top_bar(p, cr, "Cover Flow"); break;
    case S_ALBUMS: draw_list(p, cr); top_bar(p, cr, "Albums"); break;
    case S_NEW: draw_list(p, cr); top_bar(p, cr, "New"); break;
    case S_ARTISTS: draw_list(p, cr); top_bar(p, cr, "Artists"); break;
    case S_ARTIST: draw_list(p, cr); top_bar(p, cr, p->lib.artists[s->arg].name); break;
    case S_SONGS: draw_list(p, cr); top_bar(p, cr, "Songs"); break;
    case S_SETTINGS: draw_list(p, cr); top_bar(p, cr, "Settings"); break;
    case S_QUEUE: draw_queue(p, cr); top_bar(p, cr, "Queue"); break;
    case S_JUKE:
        draw_list(p, cr);
        if (!count(p, s)) g80_text_box(cr, G80_FONT_REGULAR, 34, 28, 240, TOP, 800, H - TOP, G80_ALIGN_CENTER, G80_COL_TEXT2, "No albums in the Jukebox.");
        top_bar(p, cr, "Jukebox");
        break;
    case S_MOODS: draw_moods(p, cr); top_bar(p, cr, "Moods"); break;
    case S_SUGGEST: draw_suggest(p, cr); break;
    case S_TRACKS: {
        const sr_album *al = &p->lib.albums[s->arg];
        draw_list(p, cr);
        draw_cover(p, cr, s->arg, 90, TOP + 16, 268, 0);
        char jt[40];
        if (juke_text(p, s->arg, jt, sizeof jt)[0]) {   /* on the cover's lower edge */
            cairo_rectangle(cr, 90, TOP + 16 + 268 - 44, 268, 44);
            g80_set_color(cr, 0x000000c0u);
            cairo_fill(cr);
            g80_text(cr, G80_FONT_BOLD, 28, 224 - g80_text_width(cr, G80_FONT_BOLD, 28, jt) / 2, TOP + 16 + 268 - 12, G80_COL_TEXT, jt);
        }
        text_cut(cr, G80_FONT_BOLD, 34, 32, 392, 384, G80_COL_TEXT, al->artist);
        double t = 0;
        for (int i = 0; i < al->n; i++) t += p->lib.songs[al->first + i].secs;
        char b[200], gl[48];
        if (al->year) snprintf(b, sizeof b, "%d", al->year); else b[0] = 0;
        if (t > 0) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%d min", b[0] ? ", " : "", (int)(t / 60 + .5));
        if (al->ngenres) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%s", b[0] ? ", " : "", sr_tag_label(al->genres[0], gl, sizeof gl));
        text_cut(cr, G80_FONT_REGULAR, 28, 32, 430, 384, G80_COL_TEXT2, b);
        int in = all_queued(p, al->first, al->n);
        g80_round_rect(cr, 32, AL_Y, 384, AL_H, 14);
        g80_set_color(cr, p->press == 1 ? G80_COL_PRESSED : 0x232a33ffu);
        cairo_fill(cr);
        add_glyph(cr, 78, AL_Y + AL_H / 2, in, 0);
        g80_text(cr, G80_FONT_BOLD, 36, 120, AL_Y + AL_H / 2 + 13, G80_COL_TEXT, in ? "Album in Queue" : "Add Album");
        if (p->lib.nalbums > 1) {
            g80_round_rect(cr, 32, AL_Y + AL_H + AL_GAP, 384, AL_H, 14);
            g80_set_color(cr, p->press == 2 ? G80_COL_PRESSED : 0x232a33ffu);
            cairo_fill(cr);
            g80_text(cr, G80_FONT_BOLD, 36, 224 - g80_text_width(cr, G80_FONT_BOLD, 36, "More Like This") / 2, AL_Y + AL_H + AL_GAP + AL_H / 2 + 13, G80_COL_TEXT, "More Like This");
        }
        top_bar(p, cr, al->title);
        break;
    }
    case S_NOW: draw_now(p, cr); break;
    case S_CHECK: draw_check(p, cr); break;
    }
    if (p->menu) draw_menu(p, cr);
    if (p->say[0]) g80_toast_paint(cr, 1280, SAY_BOTTOM + 32, p->say, 1);
}

/* ---------------------------------------------------------------- going about */
static void tell(app *p)
{
    char t[200];
    static const char *const N[] = { "main", "search", "flow", "albums", "artists", "artist", "tracks", "songs", "now", "settings", "queue", "new", "suggest", "moods", "jukebox", "check" };
    int s = cur_song(p);
    if (p->sk_on && g80_headless(p->a)) { snprintf(t, sizeof t, "now %.150s seek", s >= 0 ? p->lib.songs[s].title : "-"); g80_set_title(p->a, t); return; }
    if (p->menu && g80_headless(p->a)) { snprintf(t, sizeof t, "%s %d of %d", p->menu == 2 ? "more" : "menu", p->menu_sel, p->menu_n); g80_set_title(p->a, t); return; }
    if (top(p)->type == S_QUEUE && g80_headless(p->a)) snprintf(t, sizeof t, p->qu_zone ? "queue %d button %d" : "queue %d", p->nup, p->qu_sel);
    else if (top(p)->type == S_CHECK) snprintf(t, sizeof t, "check %d %s", p->ck_step, ROUTE[p->ck_route]);
    else if (top(p)->type != S_NOW && active(p) && s >= 0) snprintf(t, sizeof t, "%.150s", p->lib.songs[s].title);
    else if (top(p)->type == S_NOW) snprintf(t, sizeof t, "now %.150s", s >= 0 ? p->lib.songs[s].title : "-");
    else snprintf(t, sizeof t, "%s%s%s", N[top(p)->type], top(p)->type == S_SEARCH && p->sr_q[0] ? " " : "", top(p)->type == S_SEARCH ? p->sr_q : "");
    if (g80_headless(p->a)) { char u[300]; snprintf(u, sizeof u, "%s %d", t, top(p)->sel); g80_set_title(p->a, u); }
    else g80_set_title(p->a, s >= 0 && active(p) ? p->lib.songs[s].title : "");
}

/* ---------------------------------------------------------------- winding: the dial on the time bar */
#define SK_WAIT 350             /* ms after the last click: one seek for a whole turn, so the sound does not stutter */
#define SK_FAST 160             /* ms between two clicks: closer together is a fast turn */
#define SK_END 3                /* s: nearer to the end nobody winds, or the next song would come (surroundd.py has the same) */

static void seek_send(app *p)
{
    if (p->sk_t) g80_timer_cancel(p->a, p->sk_t);
    p->sk_t = 0;
    if (p->sk_i != p->ps.i || p->sk_gen != p->gen || !sr_up(p->link)) { p->sk_to = -1; return; }
    sr_send(p->link, "seek\t%.2f\t%d\t%d", p->sk_to, p->sk_i, ++p->sk_id);
    p->sk_sent = g80_now_ms(p->a); p->sk_ack = 0;
}
static void seek_due(g80_app *a, void *ud) { app *p = ud; p->sk_t = 0; seek_send(p); g80_redraw(a); }

static void seek_to(app *p, double to, int now)
{
    double had = pos_now(p), max = song_len(p) - SK_END;
    if (max < 0) max = 0;
    if (to > max) to = had > max ? had : max;
    if (to < 0) to = 0;
    if (to == had) return;
    if (p->sk_t) g80_timer_cancel(p->a, p->sk_t);
    p->sk_to = to; p->sk_i = p->ps.i; p->sk_gen = p->gen; p->sk_ack = 0;
    /* the song that plays must not end while another place in it is chosen */
    if (now || (playing(p) && song_len(p) - pos_player(p) < 2)) { p->sk_t = 0; seek_send(p); }
    else p->sk_t = g80_timer_add(p->a, SK_WAIT, 0, 0, seek_due, p);
    g80_redraw(p->a);
}

static void seek_turn(app *p, int n)            /* 5 s a click; a fast turn goes over to 10, then to 20 */
{
    int d = n < 0 ? -1 : 1, by = 0;
    uint64_t t = g80_now_ms(p->a);
    if (d != p->sk_dir || t - p->sk_click > SK_FAST) p->sk_run = 0;
    p->sk_dir = d; p->sk_click = t;
    for (n = abs(n); n > 0; n--) { p->sk_run++; by += p->sk_run <= 4 ? 5 : p->sk_run <= 12 ? 10 : 20; }
    seek_to(p, pos_now(p) + d * by, 0);
}

static void seek_begin(app *p)
{
    if (!sr_up(p->link)) { bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return; }
    if (p->ps.i < 0) return;
    if (song_len(p) <= 0) { bubble(p, "The length of this song is not known yet. Press play first.", 3500); return; }
    p->sk_on = 1; p->sk_run = 0;
    g80_redraw(p->a);
}

/* keep: a place that was chosen and not sent yet still counts (BACK, another screen); else it is forgotten (another song) */
static void seek_end(app *p, int keep)
{
    if (p->sk_t && keep) seek_send(p);
    else if (p->sk_t) { g80_timer_cancel(p->a, p->sk_t); p->sk_t = 0; p->sk_to = -1; }
    if (p->sk_on) { p->sk_on = 0; g80_redraw(p->a); }
}

static void seek_news(app *p, const sr_status *old)     /* the player has spoken: does the dial still wind that song? */
{
    uint64_t t = g80_now_ms(p->a);
    if (!sr_up(p->link) || old->i != p->ps.i ||
        (strcmp(old->state, "stop") && !strcmp(p->ps.state, "stop") && (!strcmp(old->state, "play") || p->ps.note[0] != '-'))) {
        int was = p->sk_on;
        seek_end(p, 0);
        if (was) tell(p);
    }
    if (p->sk_to < 0 || p->sk_t) return;
    if (!p->sk_ack && (p->ps.seek == p->sk_id || t - p->sk_sent > 2000)) p->sk_ack = t;
    if (p->sk_ack && pos_now(p) != p->sk_to) p->sk_to = -1;
}

static void stop_glide(app *p) { if (p->glide_t) g80_timer_cancel(p->a, p->glide_t); p->glide_t = 0; }

/* the queue's screen: the selection stays on its song while the list moves */
static void queue_sel(app *p)
{
    screen *s = top(p);
    if (s->type != S_QUEUE) return;
    for (int i = 0; i < p->nup; i++) if (p->up[i] == p->up_id) s->sel = i;
    if (s->sel >= p->nup) s->sel = p->nup - 1;
    if (s->sel < 0) s->sel = 0;
    p->up_id = p->nup ? p->up[s->sel] : -1;
    if (!p->nup) p->qu_zone = 0;
    show_sel(p);
}

static void go(app *p, int type, int arg, int sel)
{
    stop_glide(p);
    seek_end(p, 1);
    if (p->depth < 7) p->depth++;
    screen *s = top(p);
    s->type = type; s->arg = arg; s->sel = sel; s->scroll = 0;
    if (type == S_FLOW) p->flow = sel;
    else {
        if (type == S_SUGGEST) { compute_suggest(p, arg); s->sel = -sg_buttons(s); }           /* push, and the mix plays */
        show_sel(p);
    }
    g80_redraw(p->a);
}
static void go_now(app *p) { if (top(p)->type != S_NOW) go(p, S_NOW, 0, B_PLAY); }

static void leave(app *p)
{
    stop_glide(p);
    seek_end(p, 1);
    if (top(p)->type == S_FLOW) flow_report(p);
    p->qu_zone = 0;
    if (p->depth) { p->depth--; if (!p->depth) main_menu(p); queue_sel(p); sg_fresh(p); g80_redraw(p->a); }
}
static void go_queue(app *p)
{
    if (p->depth && p->st[p->depth - 1].type == S_QUEUE) { leave(p); return; }
    p->up_id = -1; p->qu_zone = 0; p->qu_sel = Q_PLAY;
    go(p, S_QUEUE, 0, 0);
    queue_sel(p);
}

/* ---------------------------------------------------------------- playing */
static void send_routes(app *p) { sr_send(p->link, "routes\tac3=%s\tdts=%s", ROUTE[p->routes[0]], ROUTE[p->routes[1]]); }

static void save(app *p);

/* The car's own sound test (the lab's Excursions 29 and 30) asks the same question as our sound check. Its report has a line like
 * "ac3_flag=each" (each speaker said its name) in routes.txt: that route is proven. The folders are g80x29/x29_YYYYMMDD_HHMMSS, x30_... */
static void proven(app *p, int fmt)
{
    const char *e = getenv("G80_SURROUND_X29");
    const char *pat[] = { e ? e : "/log_data/g80x*/x*/routes.txt", e ? e : "/rw_data/media/*/g80x29/reports/*/routes.txt" };
    for (int i = 0; i < 2 && p->routes[fmt] == R_NONE; i++) {
        glob_t g;
        size_t n;
        if (glob(pat[i], 0, NULL, &g)) continue;                      /* sorted: the last one is the newest */
        char *t = g.gl_pathc ? g80_read_file(g.gl_pathv[g.gl_pathc - 1], 4096, &n) : NULL;
        for (int r = R_FLAG; t && r <= R_RAW && p->routes[fmt] == R_NONE; r++) {
            char want[40];
            size_t w = (size_t)snprintf(want, sizeof want, "%s_%s=each", FMT[fmt], ROUTE[r]);
            for (const char *l = t; l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
                if (!strncmp(l, want, w) && !isalnum((unsigned char)l[w])) { p->routes[fmt] = r; break; }
        }
        if (t && p->routes[fmt]) { g80_log("surround: %s %s proven by %s", FMT[fmt], ROUTE[p->routes[fmt]], g.gl_pathv[g.gl_pathc - 1]); save(p); }
        free(t);
        globfree(&g);
    }
}

static void check_start(app *p, int fmt, int route)
{
    p->ck_fmt = fmt; p->ck_route = route; p->ck_step = 0;
    if (top(p)->type != S_CHECK) go(p, S_CHECK, 0, 0);
    top(p)->sel = 0;
    g80_redraw(p->a);
}

static void send_song(app *p, const char *cmd, int song)
{
    const sr_song *s = &p->lib.songs[song];
    const sr_album *a = &p->lib.albums[s->album];
    sr_send(p->link, "%s\t%s\t%s\t%s\t%s", cmd, s->path, s->title, a->artist, a->title);
}

static int has_format(const app *p, int fmt) { for (int i = 0; i < p->lib.nsongs; i++) if (sr_is_dts(p->lib.songs[i].path) == fmt) return 1; return 0; }

/* the formats a mix may have: those that are proven; none yet: one, so that there is one sound check and not two */
static int formats(app *p)
{
    int m = 0;
    for (int f = 0; f < 2; f++) { if (p->routes[f] == R_NONE) proven(p, f); if (p->routes[f] != R_NONE) m |= 1 << f; }
    return m ? m : has_format(p, 0) ? 1 : 2;
}

/* The songs that go on after these: like their albums, nothing heard lately. None for a list that is half the card already. */
static int tail_of(app *p, const int *songs, int n, int *out)
{
    int seeds[12], ns = 0;
    float w[12];
    sr_rec r[30];
    if (n > p->lib.nsongs / 2 && n > p->lib.albums[p->lib.songs[songs[0]].album].n) return 0;
    for (int i = 0; i < n; i++) {
        int al = p->lib.songs[songs[i]].album, k = 0;
        while (k < ns && seeds[k] != al) k++;
        if (k == 12) return 0;
        if (k == ns) { seeds[ns] = al; w[ns++] = 0; }
        w[k] += 1;
    }
    int nr = sr_suggest_mix(engine(p), seeds, w, ns, 1, r, 30);
    return sr_suggest_songs(p->sg, r, nr, seeds[ns - 1], formats(p), out, TAIL, (unsigned)g80_now_ms(p->a));
}

/* songs[0..n) from its i-th; the format is checked first if it never was. mix: a mix of this name, else suggested songs are put behind them */
static void play_list(app *p, const int *songs, int n, int i, int shuffle, double pos, const char *mix)
{
    if (n <= 0) return;
    if (!sr_up(p->link)) { bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return; }
    int *c = malloc(sizeof *c * (size_t)(n + TAIL));
    if (!c) return;
    memcpy(c, songs, sizeof *c * (size_t)n);
    int fmt = sr_is_dts(p->lib.songs[c[i]].path);
    if (p->routes[fmt] == R_NONE) proven(p, fmt);
    if (p->routes[fmt] == R_NONE) {
        free(p->pend);
        p->pend = c; p->npend = n; p->pend_i = i; p->pend_shuffle = shuffle; p->pend_pos = pos; p->pend_queue = 0; p->pend_mix = mix != NULL;
        snprintf(p->pend_name, sizeof p->pend_name, "%.79s", mix ? mix : "");
        check_start(p, fmt, R_FLAG);
        return;
    }
    int all = mix ? n : n + tail_of(p, c, n, c + n);
    snprintf(p->mix, sizeof p->mix, "%.79s", mix ? mix : "");
    whole(p->mix);
    send_routes(p);
    sr_send(p->link, "clear\t%d\t%s", ++p->gen, p->mix);           /* the driver's queue stays: the player says so in a moment */
    for (int k = 0; k < all; k++) send_song(p, mix || k >= n ? "auto" : "add", c[k]);
    sr_send(p->link, "shuffle\t%d", shuffle);
    sr_send(p->link, "play\t%d\t%.1f", i, pos);
    free(p->q);
    p->q = c; p->nq = p->own = all; p->base = mix ? 0 : n; p->nup = 0;
    p->ps.i = i; p->ps.pos = pos; p->ps.dur = 0; p->ps.next = -1; p->ps_at = g80_now_ms(p->a);
    strcpy(p->ps.state, "wait");
    p->last_note[0] = 0;
    main_menu(p);
    go_now(p);
}
static void play(app *p, const int *songs, int n, int i, int shuffle, double pos) { play_list(p, songs, n, i, shuffle, pos, NULL); }

/* a mix from the albums of a screen of suggestions */
static void play_recs(app *p, const sr_rec *r, int nr, const char *name)
{
    int s[TAIL], n = sr_suggest_songs(engine(p), r, nr, -1, formats(p), s, TAIL, (unsigned)g80_now_ms(p->a));
    if (n) play_list(p, s, n, 0, 0, 0, name);
    else bubble(p, "No songs for this mix.", 3000);
}

/* Songs like this one, or like this album. If it is playing it plays on, and they come next; else it starts with it. */
static void play_similar(app *p, int al, int song)
{
    sr_rec r[30];
    char name[128];
    int s[TAIL + 1], cs = active(p) ? cur_song(p) : -1, on = cs >= 0 && (song >= 0 ? song == cs : p->lib.songs[cs].album == al);
    int nr = sr_suggest_mix(engine(p), &al, NULL, 1, 1, r, 30), f = formats(p);
    sg_title(p, al, name, sizeof name);
    if (on) s[0] = cs;
    else if (song >= 0) s[0] = song;
    else { sr_rec one = { al, 0, 1, -1, "" }; if (!sr_suggest_songs(p->sg, &one, 1, -1, 3, s, 1, (unsigned)g80_now_ms(p->a))) return; }
    int n = sr_suggest_songs(p->sg, r, nr, al, f, s + 1, TAIL, (unsigned)g80_now_ms(p->a));
    if (!n) { bubble(p, "Nothing like that on this card.", 3000); return; }
    if (!on) { play_list(p, s, n + 1, 0, 0, 0, name); return; }
    if (!sr_up(p->link)) { bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return; }
    int *q = malloc(sizeof *q * (size_t)(n + 1));
    if (!q) return;
    memcpy(q, s, sizeof *q * (size_t)(n + 1));
    snprintf(p->mix, sizeof p->mix, "%.79s", name);
    whole(p->mix);
    seek_end(p, 1);                                             /* a place chosen on the bar is meant for the old list */
    sr_send(p->link, "keep\t%d\t%s", ++p->gen, p->mix);
    for (int k = 1; k <= n; k++) send_song(p, "auto", s[k]);
    sr_send(p->link, "filled");
    free(p->q);
    p->q = q; p->nq = p->own = n + 1; p->base = 0; p->nup = 0; p->ps.i = 0; p->ps.next = -1;
    main_menu(p);
    bubble(p, "Similar songs play after this one.", 3000);
}

/* Songs first ... into the queue; out of it when all of them are in it already. -> how many went in (out: negative) */
static int queue_songs(app *p, int first, int n)
{
    int k = 0;
    if (n <= 0) return 0;
    if (!sr_up(p->link)) { bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return 0; }
    if (all_queued(p, first, n)) {
        for (int i = 0; i < p->nup; i++) { int g = p->q[p->up[i]]; if (g >= first && g < first + n) { sr_send(p->link, "qdrop\t%d", p->up[i]); k--; } }
        return k;
    }
    for (int i = first; i < first + n; i++) {
        int fmt = sr_is_dts(p->lib.songs[i].path);
        if (p->routes[fmt] == R_NONE) proven(p, fmt);
        if (p->routes[fmt] != R_NONE) continue;
        free(p->pend);                                          /* the format's sound check first, then they are queued */
        p->pend = malloc(sizeof *p->pend);
        if (p->pend) { p->pend[0] = first; p->npend = n; p->pend_queue = 1; check_start(p, fmt, R_FLAG); }
        return 0;
    }
    send_routes(p);
    for (int i = first; i < first + n; i++) {
        if (queued(p, i) >= 0) continue;
        if (p->nup + k >= QUEUE_MAX) { bubble(p, "The queue is full: 100 songs.", 3500); break; }
        send_song(p, "queue", i);
        k++;
    }
    return k;
}

static void queue_and_say(app *p, int first, int n)     /* where no + shows what happened */
{
    char t[80];
    int k = queue_songs(p, first, n);
    if (!k || p->say[0]) return;
    snprintf(t, sizeof t, "%d song%s %s the queue.", abs(k), abs(k) == 1 ? "" : "s", k > 0 ? "added to" : "removed from");
    bubble(p, t, 2500);
}

static void sure_end(g80_app *a, void *ud) { app *p = ud; p->sure_t = p->sure = 0; g80_redraw(a); }

static void queue_press(app *p, int i)
{
    if (!qu_can(p, i)) return;
    int id = p->up[top(p)->sel];
    switch (i) {
    case Q_PLAY: p->last_note[0] = 0; send_routes(p); sr_send(p->link, "qplay\t%d", id);
        p->ps.i = id; p->ps.pos = 0; p->ps.dur = 0; p->ps_at = g80_now_ms(p->a);
        strcpy(p->ps.state, "wait");
        main_menu(p);
        go_now(p);
        break;
    case Q_TOP: sr_send(p->link, "qmove\t%d\t%d", id, -QUEUE_MAX); break;
    case Q_UP: sr_send(p->link, "qmove\t%d\t-1", id); break;
    case Q_DOWN: sr_send(p->link, "qmove\t%d\t1", id); break;
    case Q_DROP: sr_send(p->link, "qdrop\t%d", id); break;
    case Q_CLEAR:
        if (p->was_sure) { sr_send(p->link, "qclear"); break; }
        p->sure = 1;                                            /* once more within 4 s */
        if (p->sure_t) g80_timer_cancel(p->a, p->sure_t);
        p->sure_t = g80_timer_add(p->a, 4000, 0, 0, sure_end, p);
        break;
    }
    g80_redraw(p->a);
}

static void play_album(app *p, int al, int i, double pos)
{
    const sr_album *a = &p->lib.albums[al];
    int *s = malloc(sizeof *s * (size_t)a->n);
    if (!s) return;
    for (int k = 0; k < a->n; k++) s[k] = a->first + k;
    play(p, s, a->n, i, 0, pos);
    free(s);
}

static void check_stop(app *p) { free(p->pend); p->pend = NULL; if (p->ck_step == 1) sr_send(p->link, "stop"); }

static void check_press(app *p, int i)
{
    if (p->ck_step == 0) {
        if (!sr_up(p->link)) { bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return; }
        sr_send(p->link, "check\t%s\t%s", FMT[p->ck_fmt], ROUTE[p->ck_route]);
        p->ck_step = 1; p->ck_ran = 0; p->ps_at = g80_now_ms(p->a);
        strcpy(p->ps.state, "wait");
    } else if (p->ck_step == 1 || (p->ck_step == 2 && i)) {
        if (p->ck_step == 1) { sr_send(p->link, "stop"); i = 1; }
        /* noise: without the flag it would be noise too; nothing: try without it; then the car's own stereo mix */
        if (p->ck_route == R_STEREO) { p->routes[p->ck_fmt] = R_NONE; p->ck_step = 3; }
        else check_start(p, p->ck_fmt, i == 2 && p->ck_route == R_FLAG ? R_RAW : R_STEREO);
    } else if (p->ck_step == 2) { p->routes[p->ck_fmt] = p->ck_route; p->ck_step = 3; send_routes(p); save(p); }
    else {
        int *s = p->pend, n = p->npend;
        p->pend = NULL;
        p->depth--;
        if (s && p->pend_queue && p->routes[p->ck_fmt]) queue_and_say(p, s[0], n);
        else if (s && p->routes[p->ck_fmt]) play_list(p, s, n, p->pend_i, p->pend_shuffle, p->pend_pos, p->pend_mix ? p->pend_name : NULL);
        free(s);
    }
    top(p)->sel = top(p)->type == S_CHECK ? 0 : top(p)->sel;
    g80_redraw(p->a);
}

static void now_press(app *p, int b)
{
    p->last_note[0] = 0;
    switch (b) {
    case B_PREV: sr_send(p->link, "prev"); break;
    case B_NEXT: sr_send(p->link, "next"); break;
    case B_PLAY: send_routes(p); sr_send(p->link, "toggle"); break;
    case B_SHUFFLE: sr_send(p->link, "shuffle\t%d", !p->ps.shuffle); break;
    case B_REPEAT: sr_send(p->link, "repeat\t%d", (p->ps.repeat + 1) % 3); break;
    case B_QUEUE: go_queue(p); break;
    }
}

static void search_apply(app *p)
{
    stop_glide(p);
    p->sr_nres = sr_lib_search(&p->lib, p->sr_q, p->sr_hits, p->sr_cap);
    top(p)->sel = 0;
    top(p)->scroll = 0;
    if (!p->sr_nres) p->kb_zone = 1;
    kb_key k[32];
    int n = search_keys(p, k);
    if (p->kb_sel >= n) p->kb_sel = 0;
    g80_redraw(p->a);
}

static void search_open(app *p)
{
    p->sr_q[0] = 0;
    p->sr_nres = 0;
    p->sr_sym = 0;
    p->kb_zone = 1;
    p->kb_sel = 0;
    p->press = 0;
    go(p, S_SEARCH, 0, 0);
}

static void search_key_press(app *p, int idx)
{
    kb_key k[32];
    int n = search_keys(p, k);
    if (idx < 0 || idx >= n || k[idx].disabled) return;
    const kb_key *b = &k[idx];
    size_t len = strlen(p->sr_q);
    switch (b->kind) {
    case K_CHAR:
        if (len + 1 < sizeof p->sr_q) { p->sr_q[len] = b->ch; p->sr_q[len + 1] = 0; search_apply(p); }
        break;
    case K_SPACE:
        if (len && p->sr_q[len - 1] != ' ' && len + 1 < sizeof p->sr_q) { p->sr_q[len] = ' '; p->sr_q[len + 1] = 0; search_apply(p); }
        break;
    case K_BS:
        if (len) { p->sr_q[len - 1] = 0; search_apply(p); }
        if (!p->sr_q[0]) {
            kb_key k2[32];
            int n2 = search_keys(p, k2);
            if (p->kb_sel >= n2 || k2[p->kb_sel].disabled) p->kb_sel = 0;
        }
        break;
    case K_SYM:
        p->sr_sym = !p->sr_sym;
        g80_redraw(p->a);
        break;
    case K_CLEAR:
        p->sr_q[0] = 0;
        p->kb_sel = 0;
        p->kb_zone = 1;
        search_apply(p);
        break;
    case K_GO:
        if (p->sr_nres) { p->kb_zone = 0; top(p)->sel = 0; show_sel(p); g80_redraw(p->a); }
        break;
    }
}

/* the dial goes through the keys row by row and round, as on the factory keypad (Q, turned left, is the last key) */
static void kb_move(app *p, int step)
{
    kb_key k[32];
    int n = search_keys(p, k), dir = step >= 0 ? 1 : -1, left = abs(step), cur = p->kb_sel;
    while (left-- > 0) {
        int next = cur + dir;
        do next = (next + n) % n; while (k[next].disabled && ((next += dir), 1));
        cur = next;
    }
    p->kb_sel = cur;
    g80_redraw(p->a);
}

static void kb_dir(app *p, int dx, int dy)
{
    kb_key k[32];
    int n = search_keys(p, k), best = -1;
    if (p->kb_sel < 0 || p->kb_sel >= n) p->kb_sel = 0;
    double cx = k[p->kb_sel].x + k[p->kb_sel].w / 2, cy = k[p->kb_sel].y + k[p->kb_sel].h / 2, bd = 1e9;
    for (int i = 0; i < n; i++) {
        if (i == p->kb_sel || k[i].disabled) continue;
        double ix = k[i].x + k[i].w / 2, iy = k[i].y + k[i].h / 2, px = ix - cx, py = iy - cy, d;
        if (dx && (fabs(py) > 20 || (dx > 0 ? px <= 10 : px >= -10))) continue;
        if (dy && (dy > 0 ? py <= 10 : py >= -10)) continue;
        d = dx ? fabs(px) : fabs(py) + 2.5 * fabs(px);
        if (d < bd) { bd = d; best = i; }
    }
    if (best >= 0) { p->kb_sel = best; g80_redraw(p->a); }
    else if (dx < 0 && p->sr_nres) { p->kb_zone = 0; show_sel(p); g80_redraw(p->a); }
}

/* the settings that are in the menu and in Settings */
static void toggle_auto(app *p) { p->autoplay = !p->autoplay; sr_send(p->link, "autoplay\t%d", p->autoplay); save(p); g80_redraw(p->a); }
static void toggle_resume(app *p) { p->resume = !p->resume; sr_send(p->link, "autoresume\t%d", p->resume); save(p); g80_redraw(p->a); }

/* "More Like This" for an album, or for one song of it. alone: not from the menu, so BACK does not lead there */
static void more_open(app *p, int al, int song, int alone)
{
    if (al < 0 || !engine(p)) return;
    stop_glide(p);
    seek_end(p, 1);
    p->more_al = al; p->more_song = song; p->more_alone = alone;
    p->menu = 2; p->menu_sel = 1; p->press = 0;
    menu_items(p);
    g80_redraw(p->a);
}
static void more_close(app *p)          /* one step back */
{
    p->menu = p->more_alone ? 0 : 1;
    p->menu_sel = 0;
    menu_items(p);
    for (int i = 0; p->menu && i < p->menu_n; i++) if (p->menu_it[i] == MI_LIKE) p->menu_sel = i;
    g80_redraw(p->a);
}

static void more_press(app *p, int it)
{
    int al = p->more_al, g, v;
    if (it == ML_BACK) { more_close(p); return; }
    if (it == ML_NEVER) {                                       /* stays open: the tick shows it */
        if (!sr_up(p->link)) { p->menu = 0; bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return; }
        p->taste.never[al] = !p->taste.never[al];
        sr_send(p->link, "never\t%s\t%d", p->lib.songs[p->lib.albums[al].first].path, p->taste.never[al]);
        p->rec_arg = SG_NONE;
        return;
    }
    p->menu = 0;
    sr_suggest_facets(p->sg, al, &g, &v);
    switch (it) {
    case ML_MIX: play_similar(p, al, p->more_song); break;
    case ML_ALBUMS: go(p, S_SUGGEST, al, 0); break;
    case ML_GENRE: go(p, S_SUGGEST, SG_GENRE(g), 0); break;
    case ML_VIBE: go(p, S_SUGGEST, SG_VIBE(v), 0); break;
    case ML_YEARS: go(p, S_SUGGEST, SG_YEARS(p->lib.albums[al].year), 0); break;
    case ML_ARTIST: go(p, S_ARTIST, p->lib.albums[al].by, 0); break;
    }
}

static void menu_open(app *p, int on)
{
    if (on && top(p)->type == S_CHECK) return;
    stop_glide(p);
    seek_end(p, 1);
    p->menu = on; p->menu_sel = 0; p->press = 0;
    menu_items(p);
    if (on) sr_send(p->link, "car\tready");         /* the way to the car's Sound screen takes a second to open */
    g80_redraw(p->a);
}

/* Minimize: the screen closes as after BACK from the main menu, and the music goes on, for it is the service that plays. The app is
 * not "resident" (spec 30 §5.1) on purpose: CarPlay may only come over an app that is not (§5.5). So it keeps its screens in
 * surround.json, and the next start goes back to them, once. */
static void minimize(app *p)
{
    int n = snprintf(p->min_at, sizeof p->min_at, "%d %d %d %d", p->lib.nalbums, p->lib.nsongs, p->kb_zone, p->depth);
    for (int i = 0; i <= p->depth; i++) {
        const screen *s = &p->st[i];
        n += snprintf(p->min_at + n, sizeof p->min_at - (size_t)n, " %d %d %d %d", s->type, s->arg, i ? s->sel : p->main_items[s->sel], (int)s->scroll);
    }
    snprintf(p->min_q, sizeof p->min_q, "%s", p->sr_q);
    p->min = 1;
    save(p);
    g80_back_unhandled(p->a);
}

static void restore(app *p)             /* after main_menu(); another library than then: the main menu */
{
    const char *t = p->min_at;
    int al, so, zone, depth, k = 0;
    screen st[8];
    memset(st, 0, sizeof st);
    if (sscanf(t, "%d %d %d %d%n", &al, &so, &zone, &depth, &k) != 4 || al != p->lib.nalbums || so != p->lib.nsongs || depth < 0 || depth > 7) return;
    snprintf(p->sr_q, sizeof p->sr_q, "%s", p->min_q);
    if (p->sr_q[0]) p->sr_nres = sr_lib_search(&p->lib, p->sr_q, p->sr_hits, p->sr_cap);
    for (int i = 0; i <= depth; i++) {
        screen *s = &st[i];
        int y;
        t += k;
        if (sscanf(t, "%d %d %d %d%n", &s->type, &s->arg, &s->sel, &y, &k) != 4 || (i ? s->type <= S_MAIN || s->type >= S_CHECK : s->type != S_MAIN)) return;
        s->scroll = y;
        if ((s->arg < 0 && s->type != S_SUGGEST) || (s->type == S_SUGGEST && s->arg >= al) || (s->type == S_ARTIST && s->arg >= p->lib.nartists) || (s->type == S_TRACKS && s->arg >= al)) return;
        if (!i) {
            int m = s->sel;
            s->sel = 0;
            for (int j = 0; j < p->main_n; j++) if (p->main_items[j] == m) s->sel = j;
            continue;
        }
        if (s->type == S_SUGGEST) compute_suggest(p, s->arg);
        int n = s->type == S_NOW ? B_N : s->type == S_FLOW ? al : count(p, s);
        if (s->sel < (s->type == S_NOW ? B_BAR : -sg_buttons(s)) || s->sel >= n) s->sel = -sg_buttons(s);
        if (s->type == S_FLOW) p->flow = s->sel;
    }
    memcpy(p->st, st, sizeof st);
    p->depth = depth;
    p->kb_zone = zone || !p->sr_nres;
    sg_fresh(p);
    if (top(p)->type != S_NOW && top(p)->type != S_FLOW) clamp_scroll(p);
    p->min = 2;
}

/* The Jukebox line. It asks twice before it deletes what is nowhere else. */
static void juke_press(app *p)
{
    int al = juke_album(p), cs = cur_song(p);
    if (al < 0) return;
    const sr_album *a = &p->lib.albums[al];
    int j = juke_state(p, al);
    if (!sr_up(p->link)) { bubble(p, "The player is not ready yet. Try again in a moment.", 3500); return; }
    if (j == J_STORES || j == J_WAITS) { sr_send(p->link, "nostore\t%s", a->folder); bubble(p, "It is not stored.", 2500); return; }
    if (j == J_NO) {
        char g[700] = "", v[700] = "";
        for (int i = 0; i < a->ngenres; i++) snprintf(g + strlen(g), sizeof g - strlen(g), "%s%s", i ? "," : "", a->genres[i]);
        for (int i = 0; i < a->nvibes; i++) snprintf(v + strlen(v), sizeof v - strlen(v), "%s%s", i ? "," : "", a->vibes[i]);
        sr_send(p->link, "store\t%s\t%s\t%lld\t%s\t%d\t%s\t%s", a->dir, a->folder, a->added, a->genre ? a->genre : "", a->year, g, v);
        bubble(p, "Storing the album. You can go on listening.", 4000);
        return;
    }
    if (!a->card && !p->was_sure) {
        p->menu = p->sure = 1;                                  /* once more within 4 s */
        if (p->sure_t) g80_timer_cancel(p->a, p->sure_t);
        p->sure_t = g80_timer_add(p->a, 4000, 0, 0, sure_end, p);
        return;
    }
    if (!a->card && cs >= 0 && p->lib.songs[cs].album == al) {        /* its list goes, too; the driver's queue stays */
        sr_send(p->link, "stop");
        sr_send(p->link, "clear\t%d\t", ++p->gen);
        sr_send(p->link, "filled");
        p->mix[0] = 0;
        p->nq = p->own = p->base = p->nup = 0;
        p->ps.i = p->ps.next = -1;
        strcpy(p->ps.state, "stop");
    }
    sr_send(p->link, "unstore\t%s", a->folder);
}

static void menu_press(app *p, int i)
{
    menu_items(p);
    if (i < 0 || i >= p->menu_n) return;
    p->menu_sel = i;
    int it = p->menu_it[i], s = cur_song(p);
    if (it == MI_SHUFFLE || it == MI_REPEAT) { now_press(p, it == MI_SHUFFLE ? B_SHUFFLE : B_REPEAT); return; }      /* stays open */
    if (it == MI_RESUME) { toggle_resume(p); return; }
    if (it == MI_AUTO) { toggle_auto(p); return; }
    if (it >= ML_BACK) { more_press(p, it); return; }
    p->menu = 0;
    switch (it) {
    case MI_SOUND:
        if (sr_up(p->link)) sr_send(p->link, "car\tsound");
        else bubble(p, "The player is not ready yet. Try again in a moment.", 3500);
        break;
    case MI_MIN: minimize(p); break;
    case MI_JUKE: juke_press(p); break;
    case MI_NOW: go_now(p); break;
    case MI_ADD: { int first, n = songs_of(p, top(p), top(p)->sel, &first); queue_and_say(p, first, n); break; }
    case MI_LIKE: {
        int al = album_of_sel(p, top(p), top(p)->sel), first, one = songs_of(p, top(p), top(p)->sel, &first) == 1 && top(p)->type != S_ALBUMS;
        more_open(p, al, top(p)->type == S_NOW ? s : one ? first : -1, 0);
        break;
    }
    case MI_ALBUM: if (s >= 0) go(p, S_TRACKS, p->lib.songs[s].album, p->lib.songs[s].no - 1); break;
    case MI_CHECK: if (top(p)->type != S_SETTINGS) go(p, S_SETTINGS, 0, 0); break;
    case MI_STOP: p->last_note[0] = 0; sr_send(p->link, "stop"); break;
    }
}

static int menu_hit(const app *p, int x, int y)          /* app.press of what is there */
{
    if (x >= W - MB_W && y < TOP && p->st[p->depth].type != S_CHECK) return P_MENU;
    if (x >= W - MB_W - QB_W && y < TOP && queue_button(p)) return P_QUEUE;
    if (p->menu && x >= W - MN_W && y >= TOP && (y - TOP) / MN_ROW < p->menu_n) return P_ITEM + (y - TOP) / MN_ROW;
    return 0;
}

static void sg_press(app *p, int i)     /* the buttons of a screen of suggestions */
{
    char name[128];
    if (i == 1) { go(p, S_MOODS, 0, 0); return; }
    sg_title(p, top(p)->arg, name, sizeof name);
    if (p->nrec) play_recs(p, p->rec, p->nrec, name);
}

static void open_sel(app *p)
{
    screen *s = top(p);
    const sr_lib *l = &p->lib;
    int n = count(p, s);
    if (s->type == S_SEARCH && p->kb_zone) { search_key_press(p, p->kb_sel); return; }
    if (s->type == S_SUGGEST && s->sel < 0) { sg_press(p, s->sel + sg_buttons(s)); return; }
    if (s->type != S_NOW && s->type != S_CHECK && s->type != S_FLOW && (s->sel < 0 || s->sel >= n)) return;
    switch (s->type) {
    case S_MAIN:
        switch (p->main_items[s->sel]) {
        case M_SEARCH: search_open(p); break;
        case M_NOW:
            if (p->ps.i >= 0) go_now(p);
            else {
                int g = sr_lib_find(l, p->last_path, -1);
                if (g >= 0) play_album(p, l->songs[g].album, g - l->albums[l->songs[g].album].first, p->last_pos);
            }
            break;
        case M_FLOW: { int c = cur_song(p); go(p, S_FLOW, 0, c >= 0 ? l->songs[c].album : 0); break; }
        case M_ALBUMS: go(p, S_ALBUMS, 0, 0); break;
        case M_NEW: go(p, S_NEW, 0, 0); break;
        case M_ARTISTS: go(p, S_ARTISTS, 0, 0); break;
        case M_SONGS: go(p, S_SONGS, 0, 0); break;
        case M_SHUFFLE: if (l->nsongs) play(p, l->song_az, l->nsongs, (int)(g80_now_ms(p->a) * 7919u % (unsigned)l->nsongs), 1, 0); break;
        case M_SETTINGS: go(p, S_SETTINGS, 0, 0); break;
        case M_QUEUE: go_queue(p); break;
        case M_SUGGEST: go(p, S_SUGGEST, SG_YOU, 0); break;
        }
        break;
    case S_SEARCH: {
        const sr_hit *h = &p->sr_hits[s->sel];
        if (h->kind == SR_HIT_ARTIST) {
            if (l->artists[h->idx].n == 1) go(p, S_TRACKS, album_of_artist(p, h->idx, 0), 0);
            else go(p, S_ARTIST, h->idx, 0);
        } else if (h->kind == SR_HIT_ALBUM) {
            go(p, S_TRACKS, h->idx, 0);
        } else {
            const sr_song *g = &l->songs[h->idx];
            if (active(p) && cur_song(p) == h->idx) go_now(p);
            else play_album(p, g->album, g->no - 1, 0);
        }
        break;
    }
    case S_FLOW: go(p, S_TRACKS, s->sel, 0); break;
    case S_ALBUMS: go(p, S_TRACKS, l->by_title[s->sel], 0); break;
    case S_NEW: go(p, S_TRACKS, l->by_new[s->sel], 0); break;
    case S_JUKE: go(p, S_TRACKS, album_in_juke(p, s->sel), 0); break;
    case S_SUGGEST: if (s->sel < p->nrec) go(p, S_TRACKS, p->rec[s->sel].album, 0); break;
    case S_MOODS: go(p, S_SUGGEST, SG_MOOD(s->sel), 0); break;
    case S_ARTISTS: if (l->artists[s->sel].n == 1) go(p, S_TRACKS, album_of_artist(p, s->sel, 0), 0); else go(p, S_ARTIST, s->sel, 0); break;
    case S_ARTIST: go(p, S_TRACKS, album_of_artist(p, s->arg, s->sel), 0); break;
    case S_TRACKS: if (active(p) && cur_song(p) == l->albums[s->arg].first + s->sel) go_now(p); else play_album(p, s->arg, s->sel, 0); break;
    case S_SONGS: if (active(p) && cur_song(p) == l->song_az[s->sel]) go_now(p); else play(p, l->song_az, l->nsongs, s->sel, 0, 0); break;
    case S_NOW: if (s->sel == B_BAR) seek_begin(p); else now_press(p, s->sel); break;
    case S_SETTINGS:
        if (s->sel < 2) { free(p->pend); p->pend = NULL; check_start(p, s->sel, R_FLAG); }
        else if (s->sel == 2) toggle_auto(p);
        else if (s->sel == 3) toggle_resume(p);
        else if (s->sel == 5) { screen j = { .type = S_JUKE }; if (count(p, &j)) go(p, S_JUKE, 0, 0); }
        break;
    case S_QUEUE: if (p->qu_zone) queue_press(p, p->qu_sel); else { p->qu_zone = 1; p->qu_sel = Q_PLAY; } break;
    case S_CHECK: check_press(p, s->sel); break;
    }
}

/* ---------------------------------------------------------------- the player's news */
static void on_juke(app *p, int kind, const char *s)
{
    char op[8], name[256], code[16], b[96];
    int on = p->menu && p->menu_sel < p->menu_n ? p->menu_it[p->menu_sel] : -1;
    if (kind == SR_JUKE) {
        int up = p->jk_up;
        if (sscanf(s, "%7[^\t]\t%255[^\t]\t%d\t%d", op, name, &p->jk_pct, &p->jk_free) != 4) return;
        p->jk_op = op[0] == '-' ? 0 : op[0];
        snprintf(p->jk_name, sizeof p->jk_name, "%s", name);
        p->jk_up = 1;
        if (!up && top(p)->type == S_SETTINGS) clamp_scroll(p);
    } else if (kind == SR_WAITS) {
        size_t len = strlen(s) + 2;
        free(p->jk_wait);
        p->jk_wait = malloc(len);
        if (p->jk_wait) snprintf(p->jk_wait, len, "\t%s", s);
    } else if (kind == SR_THERE) {
        for (int i = 0; i < p->lib.nalbums; i++) {
            sr_album *a = &p->lib.albums[i];
            size_t len = strlen(a->folder);
            int in = 0;
            for (const char *w = s; !in && (w = strstr(w, a->folder)); w++) in = (w == s || w[-1] == '\t') && (w[len] == '\t' || !w[len]);
            a->jb = in;
            if (!in && !a->card && access(a->dir, F_OK)) p->stale = 1;
        }
        if (top(p)->type == S_JUKE) { int c = count(p, top(p)); if (top(p)->sel >= c) top(p)->sel = c ? c - 1 : 0; show_sel(p); }
    } else if (sscanf(s, "%7[^\t]\t%255[^\t]\t%15s", op, name, code) == 3 && atoi(code) != G80_JB_ECANCEL) {
        const char *t = name;
        int c = atoi(code), store = op[0] == 's';
        for (int i = 0; i < p->lib.nalbums; i++) if (!strcmp(p->lib.albums[i].folder, name)) t = p->lib.albums[i].title;
        char n[52];
        snprintf(n, sizeof n, "%s", t);
        snprintf(b, sizeof b, c == G80_JB_ENOSPC ? "No room in the Jukebox for %s" : c ? store ? "%s could not be stored" : "%s could not be removed" :
                 store ? "%s is in the Jukebox" : "%s is out of the Jukebox", whole(n));
        bubble(p, b, 4000);
    }
    if (on >= 0) {                                              /* a line of the open menu has come or gone: the selection stays on its own */
        menu_items(p);
        for (int i = 0; i < p->menu_n; i++) if (p->menu_it[i] == on) p->menu_sel = i;
        tell(p);
    }
    g80_redraw(p->a);
}

static void on_item(void *ud, int kind, int gen, int i, int n, const char *path)
{
    app *p = ud;
    if (kind >= SR_JUKE) { on_juke(p, kind, path); return; }
    if (kind == SR_LIST) {
        free(p->q);
        p->q = calloc((size_t)n + 1, sizeof *p->q);
        p->nq = p->q ? n : 0;
        for (int k = 0; k < p->nq; k++) p->q[k] = -1;
        p->gen = gen; p->own = p->base = i; p->nup = 0;
        p->mix[0] = 0;
        if (path) {
            p->base = atoi(path);
            path = strchr(path, '\t');
            snprintf(p->mix, sizeof p->mix, "%.79s", path ? path + 1 : "");
        }
        g80_redraw(p->a);
        main_menu(p);
        if (p->min == 2) { p->min = 0; if (!n && top(p)->type == S_NOW) leave(p); }     /* nothing to show there any more */
    } else if (kind == SR_SONG) {
        if (i >= 0 && i < p->nq) p->q[i] = sr_lib_find(&p->lib, path, i && p->q[i - 1] >= 0 ? p->q[i - 1] + 1 : -1);
    } else if (kind == SR_HEARD) sr_taste_album(&p->taste, &p->lib, path);
    else if (kind == SR_LATELY) {
        sr_taste_songs(&p->taste, &p->lib, i, path);
        if (!p->taste_in && p->rec_arg == SG_YOU) { compute_suggest(p, SG_YOU); g80_redraw(p->a); }     /* opened again where it was, before this came */
        p->taste_in = 1;
    } else if (gen != p->gen) return;                           /* about the list before "clear" */
    else if (kind == SR_NEW) {
        if (i < 0 || i > 1 << 20) return;
        if (i >= p->nq) {
            int *q = realloc(p->q, sizeof *q * (size_t)(i + 1));
            if (!q) return;
            for (p->q = q; p->nq <= i; p->nq++) q[p->nq] = -1;
        }
        if (p->q[i] < 0 || strcmp(p->lib.songs[p->q[i]].path, path)) p->q[i] = sr_lib_find(&p->lib, path, -1);
    } else {
        int had = p->nup, was[QUEUE_MAX];
        memcpy(was, p->up, sizeof was);
        p->nup = 0;
        for (char *e; p->nup < QUEUE_MAX; path = e) {
            long v = strtol(path, &e, 10);
            if (e == path) break;
            if (v >= 0 && v < p->nq) p->up[p->nup++] = (int)v;
        }
        if (had == p->nup && !memcmp(was, p->up, sizeof *was * (size_t)had)) return;
        if (!had != !p->nup) main_menu(p);
        queue_sel(p);
        tell(p);
        g80_redraw(p->a);
    }
}

static int library(app *p)              /* reads it, with what goes by its numbers */
{
    const char *roots[40];
    int n = p->nroot - 1;
    for (int i = 0; i < n; i++) roots[i] = p->root[i];
    sr_lib_load(&p->lib, roots, n, p->root[n]);
    g80_log("surround: %d albums, %d songs", p->lib.nalbums, p->lib.nsongs);
    p->art = calloc((size_t)p->lib.nalbums + 1, sizeof *p->art);
    p->sr_cap = p->lib.nartists + p->lib.nalbums + p->lib.nsongs;
    p->sr_hits = calloc((size_t)p->sr_cap + 1, sizeof *p->sr_hits);
    p->want_big = p->want_small = -1;
    p->len_of = -1;
    p->rec_arg = SG_NONE;
    return p->art && p->sr_hits && sr_taste_init(&p->taste, &p->lib);
}

static void unlibrary(app *p)
{
    for (int i = 0; p->art && i < p->lib.nalbums; i++) {
        if (p->art[i].big) cairo_surface_destroy(p->art[i].big);
        if (p->art[i].small) cairo_surface_destroy(p->art[i].small);
        if (p->art[i].dev) cairo_surface_destroy(p->art[i].dev);
        free(p->art[i].side); free(p->art[i].mid);
    }
    flow_drop(p);
    if (p->dev_big.s) cairo_surface_destroy(p->dev_big.s);
    if (p->mix_s) cairo_surface_destroy(p->mix_s);
    p->dev_big.s = p->mix_s = NULL;
    free(p->art); free(p->sr_hits); free(p->q); free(p->pend);
    p->art = NULL; p->sr_hits = NULL; p->q = p->pend = NULL;
    p->nq = p->nup = p->sr_nres = p->nrec = 0;
    sr_suggest_free(p->sg);
    p->sg = NULL;
    sr_taste_free(&p->taste);
    sr_lib_free(&p->lib);
}

/* An album has gone for good: all numbers change. Back to the main menu, and the player tells its list again. */
static void reload(app *p)
{
    stop_glide(p);
    seek_end(p, 0);
    if (p->load_t) g80_timer_cancel(p->a, p->load_t);
    p->load_t = p->stale = p->menu = p->press = p->depth = p->show = p->qu_zone = p->taste_in = 0;
    p->down = p->drag = 0;
    p->sr_q[0] = 0;
    unlibrary(p);
    if (!library(p)) { g80_log("surround: no memory"); g80_quit(p->a); return; }
    if (sr_lib_find(&p->lib, p->last_path, -1) < 0) p->last_path[0] = 0;
    main_menu(p);
    sr_send(p->link, "list");
    tell(p);
    g80_redraw(p->a);
}

static void poll_link(g80_app *a, void *ud)
{
    app *p = ud;
    sr_status old = p->ps;
    int was = sr_up(p->link), s0 = cur_song(p);
    int ch = sr_poll(p->link, g80_now_ms(a), &p->ps, on_item, p);
    if (!was && sr_up(p->link)) { send_routes(p); sr_send(p->link, "autoresume\t%d", p->resume); sr_send(p->link, "autoplay\t%d", p->autoplay); }
    if (ch && p->ps.gen != p->gen) { p->ps.i = old.i; p->ps.next = -1; }         /* it still speaks of the list before this one */
    if (p->stale && top(p)->type != S_CHECK) { reload(p); return; }
    flow_feed(p);
    if ((old.i < 0) != (p->ps.i < 0)) main_menu(p);
    if (s0 != cur_song(p)) tell(p);
    if (ch) p->ps_at = g80_now_ms(a);
    if (p->ps.dur > 0 && strcmp(p->ps.state, "check") && cur_song(p) >= 0) { p->len_of = cur_song(p); p->len = p->ps.dur; }
    seek_news(p, &old);
    if (ch) {
        if (strcmp(p->ps.note, p->last_note)) {
            static const char *const T[][2] = {
                { "disc", "A disc is playing. Select the radio, then try again." },
                { "other", "The car switched to another source. Press play to come back." },
                { "app", "Another app is playing. Press play to come back." },
                { "device", "The sound output is busy. Is CarPlay's audio relay on?" },
                { "file", "A song could not be read and was skipped." },
                { "no-source", "The car did not answer. Select the radio, then try again." },
                { "check-needed", "This format needs a sound check first: Settings." } };
            for (size_t i = 0; i < sizeof T / sizeof *T; i++) if (!strcmp(p->ps.note, T[i][0])) bubble(p, T[i][1], 5000);
            snprintf(p->last_note, sizeof p->last_note, "%s", p->ps.note);
        }
        if (top(p)->type == S_CHECK && p->ck_step == 1) {
            if (!strcmp(p->ps.state, "check")) p->ck_ran = 1;
            else if (!strcmp(p->ps.state, "stop")) {
                if (p->ck_ran) p->ck_step = 2; else if (p->ps.note[0] != '-') p->ck_step = 0;
                top(p)->sel = 0;
            }
        }
        if (old.next != p->ps.next || strcmp(old.state, p->ps.state) || s0 != cur_song(p) || old.shuffle != p->ps.shuffle || old.repeat != p->ps.repeat) g80_redraw(a);
    }
    if (top(p)->type == S_NOW || top(p)->type == S_CHECK) {
        static int beat;
        if (++beat % 3 == 0 || ch) g80_redraw(a);
    }
}

static void slide(g80_app *a, void *ud)         /* another cover beside the menu */
{
    app *p = ud;
    if (top(p)->type == S_MAIN && cur_song(p) < 0 && p->lib.nalbums > 1) { p->show++; g80_redraw(a); }
}

/* ---------------------------------------------------------------- input */
static void move(app *p, int n)
{
    screen *s = top(p);
    g80_button b[3];
    int c = s->type == S_NOW ? B_N : s->type == S_CHECK ? check_buttons(p, b) : s->type == S_FLOW ? p->lib.nalbums : count(p, s);
    stop_glide(p);
    s->sel += n;
    if (s->sel >= c) s->sel = c - 1;
    if (s->sel < 0 && !(s->type == S_SUGGEST && s->sel >= -sg_buttons(s))) s->sel = s->type == S_NOW ? B_BAR : -sg_buttons(s);
    if (s->type == S_FLOW) flow_go(p); else if (s->type != S_NOW && s->type != S_CHECK) show_sel(p);
    if (s->type == S_QUEUE) p->up_id = p->nup ? p->up[s->sel] : -1;
    g80_redraw(p->a);
}

static void queue_move(app *p, int n)           /* the dial on the queue's buttons: those that do nothing now are passed over */
{
    for (int d = n > 0 ? 1 : -1, i = p->qu_sel + d; n && i >= 0 && i < Q_N; i += d) if (qu_can(p, i)) { p->qu_sel = i; n -= d; }
    g80_redraw(p->a);
}

static void on_key(g80_app *a, g80_key k, g80_keystate st, int n, void *ud)
{
    app *p = ud;
    if (st != G80_PRESS) return;
    bubble_off(p);
    p->was_sure = p->sure; p->sure = 0;
    int t = top(p)->type, zone = t == S_QUEUE && p->qu_zone, first;
    if (k == G80_KEY_MENU) { menu_open(p, !p->menu); tell(p); return; }
    if (p->menu) {
        int d = k == G80_KEY_JOG ? n : k == G80_KEY_UP ? -1 : k == G80_KEY_DOWN ? 1 : 0;
        if (k == G80_KEY_BACK || k == G80_KEY_LEFT) { if (p->menu == 2) more_close(p); else p->menu = 0; }
        else if (k == G80_KEY_PUSH) menu_press(p, p->menu_sel);
        else if (d) { p->menu_sel += d; if (p->menu_sel < 0) p->menu_sel = 0; menu_items(p); }
        g80_redraw(a);
        tell(p);
        return;
    }
    if (p->sk_on) {                                              /* up and down: too easy to do by accident here */
        if (k == G80_KEY_JOG && n) seek_turn(p, n);
        else if (k == G80_KEY_PUSH) { if (p->sk_t) seek_send(p); now_press(p, B_PLAY); }
        else if (k == G80_KEY_BACK) seek_end(p, 1);
        else if (k == G80_KEY_LEFT || k == G80_KEY_RIGHT) { seek_end(p, 0); now_press(p, k == G80_KEY_LEFT ? B_PREV : B_NEXT); }
        tell(p);
        return;
    }
    switch (k) {
    case G80_KEY_BACK:
        if (t == S_CHECK) check_stop(p);
        if (zone) { p->qu_zone = 0; g80_redraw(a); break; }
        if (p->depth) leave(p); else { save(p); g80_back_unhandled(a); return; }
        break;
    case G80_KEY_JOG: if (t == S_SEARCH && p->kb_zone) kb_move(p, n); else if (zone) queue_move(p, n); else move(p, n); break;
    case G80_KEY_UP: if (t == S_SEARCH && p->kb_zone) kb_dir(p, 0, -1); else if (zone) queue_move(p, -1); else if (t == S_MOODS) move(p, -2); else move(p, -1); break;
    case G80_KEY_DOWN: if (t == S_SEARCH && p->kb_zone) kb_dir(p, 0, 1); else if (zone) queue_move(p, 1); else if (t == S_MOODS) move(p, 2); else move(p, 1); break;
    case G80_KEY_PUSH: open_sel(p); break;
    case G80_KEY_RIGHT:
        if (t == S_NOW) now_press(p, B_NEXT);
        else if (t == S_FLOW || t == S_MOODS) move(p, 1);
        else if (t == S_SEARCH && p->kb_zone) kb_dir(p, 1, 0);
        else if (t == S_SEARCH) { p->kb_zone = 1; g80_redraw(a); }
        else if (t == S_SUGGEST && top(p)->sel < 0) move(p, -top(p)->sel);        /* from the buttons over to the albums */
        else if (t == S_TRACKS || t == S_SONGS || t == S_SUGGEST) { int c = songs_of(p, top(p), top(p)->sel, &first); queue_songs(p, first, c); }
        else if (t != S_CHECK && !zone) open_sel(p);
        break;
    case G80_KEY_LEFT:
        if (t == S_NOW) now_press(p, B_PREV);
        else if (zone) { p->qu_zone = 0; g80_redraw(a); }
        else if (t == S_FLOW || t == S_MOODS) move(p, -1);
        else if (t == S_SEARCH && p->kb_zone) kb_dir(p, -1, 0);
        else if (t == S_SUGGEST && top(p)->sel >= 0) move(p, -top(p)->sel - sg_buttons(top(p)));       /* back over to "Play Mix" */
        else if (t != S_CHECK && p->depth) leave(p);
        break;
    default: return;
    }
    tell(p);
}

static int now_hit(int x, int y)
{
    for (int i = 0; i < B_N; i++) {
        double bx, by, bw, bh;
        now_btn(i, &bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh) return i + 1;
    }
    return 0;
}

static void glide(g80_app *a, void *ud)
{
    app *p = ud;
    top(p)->scroll += p->vel * 30;
    p->vel *= .93;
    double was = top(p)->scroll;
    clamp_scroll(p);
    if (fabs(p->vel) < .04 || was != top(p)->scroll) stop_glide(p);
    g80_redraw(a);
}

static int tracks_hit(const app *p, int x, int y)       /* 1 "Add Album", 2 "More Like This" */
{
    if (x >= 440 || y < AL_Y) return 0;
    return y < AL_Y + AL_H + AL_GAP / 2 ? 1 : p->lib.nalbums > 1 ? 2 : 0;
}

/* did the finger go down on buttons, not on the list? */
static int beside(const app *p)
{
    int t = p->st[p->depth].type;
    return t == S_NOW || t == S_CHECK || t == S_MOODS || (t == S_SEARCH && p->down_x >= SR_LW) || (t == S_QUEUE && p->down_x >= QU_LW) ||
        (t == S_TRACKS && p->down_x < 440 && p->down_y >= AL_Y) || (t == S_SUGGEST && p->down_x < 440 && p->down_y >= SG_BY);
}

static void on_pointer(g80_app *a, g80_ptr kind, int x, int y, void *ud)
{
    app *p = ud;
    screen *s = top(p);
    uint64_t t = g80_now_ms(a);
    if (kind == G80_PTR_DOWN) {
        bubble_off(p);
        stop_glide(p);
        p->down = 1; p->drag = 0; p->down_y = p->last_y = y; p->down_x = x; p->down_scroll = s->scroll; p->down_flow = p->flow; p->vel = 0; p->last_t = t;
    }
    if (p->menu || p->press >= P_QUEUE || (kind == G80_PTR_DOWN && menu_hit(p, x, y))) {
        int was = p->press;
        p->press = kind == G80_PTR_UP ? 0 : menu_hit(p, x, y);
        if (was != p->press) g80_redraw(a);
    } else if (beside(p)) {
        int was = p->press;
        p->press = 0;
        if (kind != G80_PTR_UP) {
            g80_button b[3];
            if (s->type == S_NOW) p->press = now_hit(x, y);
            else if (s->type == S_SEARCH) p->press = kb_hit(p, x, y);
            else if (s->type == S_QUEUE) p->press = qu_hit(p, x, y);
            else if (s->type == S_TRACKS) p->press = tracks_hit(p, x, y);
            else if (s->type == S_SUGGEST) p->press = sg_hit(s, x, y);
            else if (s->type == S_MOODS) p->press = mood_hit(x, y);
            else for (int i = 0, n = check_buttons(p, b); i < n; i++) if (g80_button_hit(&b[i], x, y)) p->press = i + 1;
        }
        if (was != p->press) g80_redraw(a);
    } else if (kind == G80_PTR_MOVE && p->down) {
        if (abs(y - (int)p->down_y) > 24 || (s->type == S_FLOW && abs(x - p->down_x) > 24)) p->drag = 1;
        if (p->drag && s->type == S_FLOW) {
            p->flow = p->down_flow - (x - p->down_x) / 200.0;            /* drawn by flow_step */
            if (p->flow < 0) p->flow = 0;
            if (p->flow > p->lib.nalbums - 1) p->flow = p->lib.nalbums - 1;
            s->sel = (int)(p->flow + .5);
            flow_go(p);
        } else if (p->drag) {
            s->scroll = p->down_scroll - (y - p->down_y);
            clamp_scroll(p);
            if (t > p->last_t) { p->vel = .6 * p->vel + .4 * (p->last_y - y) / (double)(t - p->last_t); p->last_t = t; p->last_y = y; }
            g80_redraw(a);
        }
    }
    if (kind == G80_PTR_UP) {
        p->down = 0;
        if (s->type == S_FLOW) flow_go(p);
        else if (p->drag && !beside(p) && fabs(p->vel) > .1 && t - p->last_t < 80)
            p->glide_t = g80_timer_add(a, 30, 30, 0, glide, p);
    }
}

static void on_tap(g80_app *a, int x, int y, void *ud)
{
    app *p = ud;
    screen *s = top(p);
    if (p->drag) return;
    p->was_sure = p->sure; p->sure = 0;
    int m = menu_hit(p, x, y);
    if (m || p->menu) {
        if (m == P_QUEUE) { p->menu = 0; if (s->type == S_QUEUE) leave(p); else go_queue(p); }
        else if (m == P_MENU) menu_open(p, !p->menu); else if (m) menu_press(p, m - P_ITEM); else menu_open(p, 0);
        g80_redraw(a);
        tell(p);
        return;
    }
    if (s->type == S_NOW) {
        int b = now_hit(x, y);
        if (b) { seek_end(p, b - 1 != B_PREV && b - 1 != B_NEXT); s->sel = b - 1; now_press(p, b - 1); }
        else if (x >= NX - 20 && y > BAR_Y - 44 && y < BAR_Y + 66 && p->ps.i >= 0 && song_len(p) > 0)
            seek_to(p, song_len(p) * (x - NX - 7) / (NW - 26), 1);
         else if (x < NX - 20 && cur_song(p) >= 0 && y > TOP) {
            const sr_song *g = &p->lib.songs[cur_song(p)];
            go(p, S_TRACKS, g->album, g->no - 1);
        }
    } else if (s->type == S_CHECK) {
        g80_button b[3];
        for (int i = 0, n = check_buttons(p, b); i < n; i++) if (g80_button_hit(&b[i], x, y)) { check_press(p, i); break; }
    } else if (s->type == S_FLOW) {
        int hit = s->sel;
        if (x < W / 2 - FL_S / 2 - 10 || x > W / 2 + FL_S / 2 + 10) {
            int best = 1 << 20;
            for (int i = 0; i < p->lib.nalbums; i++) {
                int q = i * FL_Q - flow_q(p), off = abs(fl_x(q) + fl_width(fl_part(q)) / 2 - x);
                if (i != s->sel && off < best) { best = off; hit = i; }
            }
        }
        if (hit == s->sel) open_sel(p); else { s->sel = hit; flow_go(p); }
    } else if (s->type == S_SEARCH && x >= SR_LW) {
        int hit = kb_hit(p, x, y);
        if (hit) {
            p->kb_zone = 1;
            p->kb_sel = hit - 1;
            search_key_press(p, hit - 1);
        }
    } else if (s->type == S_QUEUE && x >= QU_LW) {
        int b = qu_hit(p, x, y);
        p->qu_zone = 0;
        if (b) queue_press(p, b - 1);
    } else if (s->type == S_TRACKS && x < 440) {
        int b = tracks_hit(p, x, y);
        if (b == 1) queue_songs(p, p->lib.albums[s->arg].first, p->lib.albums[s->arg].n);
        else if (b == 2) more_open(p, s->arg, -1, 1);
    } else if (s->type == S_SUGGEST && x < 440) {
        int b = sg_hit(s, x, y);
        if (b) { s->sel = b - 1 - sg_buttons(s); sg_press(p, b - 1); }
        else if (y > TOP + 16 && y < TOP + 316 && s->sel >= 0 && s->sel < p->nrec) open_sel(p);          /* the cover */
    } else if (s->type == S_MOODS) {
        int hit = mood_hit(x, y);
        if (hit) { s->sel = hit - 1; open_sel(p); }
    } else if (y >= TOP && x >= list_x(s) && x < list_x(s) + list_w(s)) {
        int i = (int)((y - TOP + s->scroll) / ROW);
        int first;
        if (i >= count(p, s)) ;
        else if (x >= list_x(s) + list_w(s) - add_w(p, s, i)) { s->sel = i; int c = songs_of(p, s, i, &first); queue_songs(p, first, c); }
        else if (s->type == S_QUEUE) { s->sel = i; p->up_id = p->up[i]; p->qu_zone = 0; }       /* only selected: the buttons do the rest */
        else { if (s->type == S_SEARCH) p->kb_zone = 0; s->sel = i; open_sel(p); }
    } else if (s->type == S_MAIN && x > 700 && cur_song(p) >= 0) go_now(p);
    g80_redraw(a);
    tell(p);
}


/* ---------------------------------------------------------------- what is kept */
static void save(app *p)
{
    char f[600], b[4600], q[2200] = "", m[900] = "";      /* g80j_quote appends */
    int s = cur_song(p);
    if (s >= 0 && !p->ps.shuffle && p->ps.i < p->base && p->base == p->lib.albums[p->lib.songs[s].album].n) {
        snprintf(p->last_path, sizeof p->last_path, "%s", p->lib.songs[s].path);
        p->last_pos = pos_now(p);
    }
    g80j_quote(q, sizeof q, p->last_path);
    if (p->min == 1) {
        snprintf(m, sizeof m, ", \"screens\": \"%s\", \"search\": ", p->min_at);
        g80j_quote(m, sizeof m, p->min_q);
    }
    int n = snprintf(b, sizeof b, "{\"ac3\": %d, \"dts\": %d, \"song\": %s, \"pos\": %.1f, \"resume\": %d, \"autoplay\": %d%s}\n", p->routes[0], p->routes[1], q, p->last_pos, p->resume, p->autoplay, m);
    if (n > 0 && n < (int)sizeof b && g80_save_path(p->a, "surround.json", f, sizeof f)) g80_write_atomic(f, b, (size_t)n);
}

static void load(app *p)
{
    char f[600];
    size_t n;
    char *t = g80_save_path(p->a, "surround.json", f, sizeof f) ? g80_read_file(f, 8192, &n) : NULL;
    if (!t) return;
    g80j *j = g80j_parse(t, n, NULL, 0);
    for (int i = 0; i < 2; i++) { int r = (int)g80j_getn(j, FMT[i], 0); p->routes[i] = r > 0 && r <= R_STEREO ? r : R_NONE; }
    p->resume = g80j_getn(j, "resume", 1) != 0;
    p->autoplay = g80j_getn(j, "autoplay", 1) != 0;
    const char *s = g80j_gets(j, "song", "");
    if (sr_lib_find(&p->lib, s, -1) >= 0) { snprintf(p->last_path, sizeof p->last_path, "%s", s); p->last_pos = g80j_getn(j, "pos", 0); }
    snprintf(p->min_at, sizeof p->min_at, "%s", g80j_gets(j, "screens", ""));
    snprintf(p->min_q, sizeof p->min_q, "%s", g80j_gets(j, "search", ""));
    g80j_free(j);
    free(t);
}

/* What was asked of the player goes out now: in the background we are stopped (SIGSTOP), and it would arrive minutes later. */
static void on_quit(g80_app *a, void *ud) { app *p = ud; (void)a; seek_end(p, 1); sr_flush(p->link); save(p); }
static void on_bg(g80_app *a, void *ud) { app *p = ud; (void)a; stop_glide(p); seek_end(p, 1); sr_flush(p->link); save(p); }
static void on_fg(g80_app *a, void *ud) { (void)ud; g80_redraw(a); }

int main(int argc, char **argv)
{
    static app P;
    app *p = &P;
    g80_app *a = g80_init(&argc, argv, "surround");
    if (!a) return 1;
    p->a = a;
    /* the card this app is on, then the other places a medium can be */
    int n = 0;
    const char *e = getenv("G80_SURROUND_ROOT"), *d = getenv("G80_APP_DIR");
    if (e) snprintf(p->root[n++], sizeof p->root[0], "%s", e);
    else {
        if (d) snprintf(p->root[n++], sizeof p->root[0], "%.380s/../../Surround", d);
        snprintf(p->root[n++], sizeof p->root[0], "/navi/Surround");
        DIR *m = opendir("/rw_data/media");
        for (struct dirent *x; m && (x = readdir(m)) && n < 40;)
            if (x->d_name[0] != '.') snprintf(p->root[n++], sizeof p->root[0], "/rw_data/media/%.255s/Surround", x->d_name);
        if (m) closedir(m);
    }
    if (g80_jukebox_root("surround", p->root[n], sizeof p->root[0]) != G80_JB_OK) p->root[n][0] = 0;
    p->nroot = n + 1;
    p->fj.fd = -1;
    p->dec = bs_img_cache_new(2);
    if (!p->dec || !library(p)) return 1;
    strcpy(p->ps.state, "stop");
    p->ps.i = p->ps.next = -1;
    p->sk_to = -1;
    p->sk_id = (int)(time(NULL) & 0xffffff);                     /* the player may still name the last one of the screen before us */
    p->resume = p->autoplay = 1;
    load(p);
    proven(p, 0);
    proven(p, 1);
    const char *sock = getenv("G80_SURROUND_SOCK");
    p->link = sr_link_new(sock ? sock : "/tmp/g80surround.sock", g80_headless(a) && getenv("G80_SURROUND_FAKE"));
    if (!p->link) return 1;
    main_menu(p);
    restore(p);
    g80_timer_add(a, 20, 100, 0, poll_link, p);
    g80_timer_add(a, 5000, 5000, 0, slide, p);
    g80_callbacks cb;
    memset(&cb, 0, sizeof cb);
    cb.on_draw = draw; cb.on_key = on_key; cb.on_pointer = on_pointer; cb.on_tap = on_tap;
    cb.on_quit = on_quit; cb.on_bg = on_bg; cb.on_fg = on_fg;
    int rc = g80_run(a, &cb, p);
    unlibrary(p);
    sr_put_free(p->flow_s);
    bs_img_cache_free(p->dec);
    free(p->jk_wait);
    sr_link_free(p->link);
    return rc;
}
