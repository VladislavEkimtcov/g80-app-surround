/* sr_link.c: see sr_link.h. Never blocks: the service may be asleep, restarting or gone. */
#include "sr_link.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

struct sr_link {
    char path[100];
    int fd, fake;
    uint64_t next_try, fake_at;
    char *out; size_t nout, cap;
    char in[65536]; size_t nin;
    sr_status f;                /* the stand-in's state */
    char **q; int nq;
    int own, gen, at, nord, ord[4096];      /* the order, and the driver's queue in it */
    char **old; int nold;
    int told;
};

sr_link *sr_link_new(const char *path, int fake)
{
    sr_link *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    snprintf(l->path, sizeof l->path, "%s", path);
    l->fd = -1; l->fake = fake;
    strcpy(l->f.state, "stop"); strcpy(l->f.note, "-"); strcpy(l->f.route, "-");
    l->f.i = l->f.next = l->at = -1;
    return l;
}

static void drop(sr_link *l)
{
    if (l->fd >= 0) close(l->fd);
    l->fd = -1; l->nout = l->nin = 0;
}

static void fake_free(char ***q, int *n) { for (int i = 0; i < *n; i++) free((*q)[i]); free(*q); *q = NULL; *n = 0; }
static void fake_clear(sr_link *l) { fake_free(&l->q, &l->nq); l->own = l->nord = 0; l->at = -1; }
static int fake_up(const sr_link *l) { int j = l->at + 1; while (j < l->nord && l->ord[j] >= l->own) j++; return j - l->at - 1; }
static int fake_add(sr_link *l, const char *a, size_t len)
{
    char **q = l->nord < 4096 ? realloc(l->q, sizeof *q * (size_t)(l->nq + 1)) : NULL;
    if (!q) return -1;
    l->q = q;
    q[l->nq++] = strndup(a, len);
    return l->nq - 1;
}
static void fake_put(sr_link *l, int at, int id) { memmove(l->ord + at + 1, l->ord + at, sizeof *l->ord * (size_t)(l->nord++ - at)); l->ord[at] = id; }
static void fake_cut(sr_link *l, int at) { memmove(l->ord + at, l->ord + at + 1, sizeof *l->ord * (size_t)(--l->nord - at)); }
static void fake_go(sr_link *l, int at)
{
    l->at = l->nord ? (at + l->nord) % l->nord : -1;
    l->f.i = l->at >= 0 ? l->ord[l->at] : -1;
    l->f.pos = 0; l->f.dur = 200;
}

void sr_link_free(sr_link *l) { if (!l) return; drop(l); fake_clear(l); fake_free(&l->old, &l->nold); free(l->out); free(l); }
int sr_up(const sr_link *l) { return l->fake || l->fd >= 0; }

/* what surroundd would do, without sound: 200 s songs, a 7.9 s sound check */
static void fake_cmd(sr_link *l, char *s)
{
    sr_status *f = &l->f;
    char *a = strchr(s, '\t');
    if (a) *a++ = 0;
    const char *say = getenv("G80_SURROUND_SAY");           /* tests: the note after a song was seeked */
    snprintf(f->note, sizeof f->note, "%s", say && !strcmp(s, "seek") ? say : "-");
    int up = fake_up(l), k = -1;
    if (a && s[0] == 'q' && strcmp(s, "queue")) {            /* qmove, qdrop, qplay: where the song is in the order */
        for (int j = l->at + 1; j <= l->at + up; j++) if (l->ord[j] == atoi(a)) k = j;
        if (k < 0) return;
    }
    if (!strcmp(s, "clear")) {
        fake_free(&l->old, &l->nold);
        l->old = calloc((size_t)up + 1, sizeof *l->old);         /* the driver's queue comes back with "play" */
        for (int j = 0; l->old && j < up; j++) l->old[l->nold++] = strdup(l->q[l->ord[l->at + 1 + j]]);
        fake_clear(l); f->qver++; f->n = 0; f->i = -1; strcpy(f->state, "stop");
        if (a) l->gen = atoi(a);
    }
    else if (!strcmp(s, "keep") && a) {                      /* the song that is on becomes the first of a new list */
        char *q = l->at >= 0 ? strdup(l->q[l->ord[l->at]]) : NULL;
        fake_free(&l->old, &l->nold);
        l->old = calloc((size_t)up + 1, sizeof *l->old);
        for (int j = 0; l->old && j < up; j++) l->old[l->nold++] = strdup(l->q[l->ord[l->at + 1 + j]]);
        fake_clear(l);
        if (q) { l->ord[l->nord++] = fake_add(l, q, strlen(q)); l->own = l->nq; l->at = f->i = 0; }
        free(q);
        l->gen = atoi(a);
    }
    else if (!strcmp(s, "filled")) {
        for (int j = 0; j < l->nold; j++) { int id = fake_add(l, l->old[j], strlen(l->old[j])); if (id >= 0) fake_put(l, l->at + 1 + j, id); }
        fake_free(&l->old, &l->nold);
    }
    else if ((!strcmp(s, "add") || !strcmp(s, "auto")) && a) { int id = fake_add(l, a, strcspn(a, "\t")); if (id >= 0) { l->ord[l->nord++] = id; l->own = f->n = l->nq; f->qver++; } }
    else if (!strcmp(s, "queue") && a) { int id = fake_add(l, a, strcspn(a, "\t")); if (id >= 0) fake_put(l, l->at + 1 + up, id); }
    else if (!strcmp(s, "qclear")) { while (up--) fake_cut(l, l->at + 1); }
    else if (!strcmp(s, "qdrop")) fake_cut(l, k);
    else if (!strcmp(s, "qmove") || !strcmp(s, "qplay")) {
        int id = l->ord[k], play = s[1] == 'p', to = play ? l->at + 1 : k + (strchr(a, '\t') ? atoi(strchr(a, '\t') + 1) : 0);
        fake_cut(l, k);
        fake_put(l, to <= l->at ? l->at + 1 : to > l->at + up ? l->at + up : to, id);
        if (play) { fake_go(l, l->at + 1); strcpy(f->state, "play"); }
    }
    else if (!strcmp(s, "play") && a) {
        char *b = strchr(a, '\t');
        fake_go(l, atoi(a)); f->pos = b ? atof(b + 1) : 0; strcpy(f->state, "play");
        for (int j = 0; j < l->nold; j++) { int id = fake_add(l, l->old[j], strlen(l->old[j])); if (id >= 0) fake_put(l, l->at + 1 + j, id); }
        fake_free(&l->old, &l->nold);
    }
    else if (!strcmp(s, "toggle") && l->at < 0) { fake_go(l, 0); if (l->nord) strcpy(f->state, "play"); }
    else if (!strcmp(s, "toggle")) strcpy(f->state, strcmp(f->state, "play") ? "play" : "pause");
    else if (!strcmp(s, "next")) fake_go(l, l->at + 1);
    else if (!strcmp(s, "prev")) { if (f->pos < 4) fake_go(l, l->at - 1); f->pos = 0; }
    else if (!strcmp(s, "seek") && a) { char *b = strrchr(a, '\t'); f->pos = atof(a); if (b) f->seek = atoi(b + 1); }
    else if (!strcmp(s, "stop")) strcpy(f->state, "stop");
    else if (!strcmp(s, "shuffle") && a) f->shuffle = atoi(a);
    else if (!strcmp(s, "repeat") && a) f->repeat = atoi(a);
    else if (!strcmp(s, "check")) { strcpy(f->state, "check"); f->pos = 0; f->dur = 7.9; }
    f->gen = l->gen;
    f->next = l->at + 1 < l->nord ? l->ord[l->at + 1] : -1;
    l->told = 0;
}

void sr_send(sr_link *l, const char *fmt, ...)
{
    char b[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b - 1, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof b - 1) return;
    if (l->fake) { fake_cmd(l, b); return; }
    if (l->fd < 0 || l->nout > 8u << 20) return;
    b[n++] = '\n';
    if (l->nout + (size_t)n > l->cap) {
        size_t c = (l->nout + (size_t)n) * 2;
        char *o = realloc(l->out, c);
        if (!o) return;
        l->out = o; l->cap = c;
    }
    memcpy(l->out + l->nout, b, (size_t)n);
    l->nout += (size_t)n;
}

static int parse(sr_status *st, char *s)
{
    char *f[15];
    int n = 0;
    for (char *t; n < 15 && (t = strsep(&s, "\t"));) f[n++] = t;
    if (n < 11) return 0;
    snprintf(st->state, sizeof st->state, "%s", f[1]);
    st->i = atoi(f[2]); st->pos = atof(f[3]); st->dur = atof(f[4]);
    st->shuffle = atoi(f[5]); st->repeat = atoi(f[6]);
    snprintf(st->route, sizeof st->route, "%s", f[7]);
    snprintf(st->note, sizeof st->note, "%s", f[8]);
    st->qver = atoi(f[9]); st->n = atoi(f[10]);
    st->seek = n > 11 ? atoi(f[11]) : 0; st->held = n > 12 && atoi(f[12]);
    st->next = n > 13 ? atoi(f[13]) : -1; st->gen = n > 14 ? atoi(f[14]) : 0;
    return 1;
}

void sr_flush(sr_link *l)
{
    while (l->fd >= 0 && l->nout) {
        ssize_t w = send(l->fd, l->out, l->nout, 0);
        if (w < 0) { if (errno != EAGAIN && errno != EINTR) drop(l); return; }
        l->nout -= (size_t)w;
        memmove(l->out, l->out + w, l->nout);
    }
}

int sr_poll(sr_link *l, uint64_t now, sr_status *st, sr_item_fn item, void *ud)
{
    if (l->fake) {
        double dt = l->fake_at ? (double)(now - l->fake_at) / 1000 : 0;
        l->fake_at = now;
        int run = !strcmp(l->f.state, "play") || !strcmp(l->f.state, "check");
        if (run) l->f.pos += dt;
        if (run && l->f.pos >= l->f.dur) { if (l->f.state[0] == 'c') strcpy(l->f.state, "stop"); else fake_cmd(l, (char[]){"next"}); }
        int ch = run || !l->told;
        if (!l->told && item) {
            char b[4096 * 5];
            size_t n = 0;
            int up = fake_up(l);
            b[0] = 0;
            if (l->at >= 0 && l->ord[l->at] >= l->own) item(ud, SR_NEW, l->gen, l->ord[l->at], 0, l->q[l->ord[l->at]]);
            for (int j = l->at + 1; j <= l->at + up; j++) {
                item(ud, SR_NEW, l->gen, l->ord[j], 0, l->q[l->ord[j]]);
                n += (size_t)snprintf(b + n, sizeof b - n, "%d ", l->ord[j]);
            }
            item(ud, SR_UP, l->gen, 0, 0, b);
        }
        l->told = 1;
        *st = l->f;
        return ch;
    }
    if (l->fd < 0) {
        if (now < l->next_try) return 0;
        l->next_try = now + 500;
        struct sockaddr_un a = { .sun_family = AF_UNIX };
        snprintf(a.sun_path, sizeof a.sun_path, "%.90s", l->path);
        l->fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (l->fd < 0) return 0;
        fcntl(l->fd, F_SETFD, FD_CLOEXEC);
        fcntl(l->fd, F_SETFL, O_NONBLOCK);
        if (connect(l->fd, (struct sockaddr *)&a, sizeof a)) { drop(l); return 0; }
        sr_send(l, "list");
    }
    int ch = 0;
    for (;;) {
        ssize_t r = recv(l->fd, l->in + l->nin, sizeof l->in - 1 - l->nin, 0);
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) { drop(l); return ch; }
        if (r < 0) break;
        l->nin += (size_t)r;
        l->in[l->nin] = 0;
        char *p = l->in, *e;
        while ((e = memchr(p, '\n', (size_t)(l->in + l->nin - p)))) {
            *e = 0;
            if (!strncmp(p, "st\t", 3)) ch |= parse(st, p);
            else if (!strncmp(p, "q\t", 2)) { int v, n, g, own, k = 0; if (sscanf(p + 2, "%d %d %d %d%n", &v, &n, &g, &own, &k) == 4 && p[2 + k] == '\t') item(ud, SR_LIST, g, own, n, p + 3 + k); }
            else if (!strncmp(p, "qi\t", 3)) {
                char *t = strchr(p + 3, '\t');
                if (t) { t[1 + strcspn(t + 1, "\t")] = 0; item(ud, SR_SONG, 0, atoi(p + 3), 0, t + 1); }
            }
            else if (!strncmp(p, "qn\t", 3)) { int g, i, k = 0; if (sscanf(p + 3, "%d %d%n", &g, &i, &k) == 2 && p[3 + k] == '\t') item(ud, SR_NEW, g, i, 0, p + 4 + k); }
            else if (!strncmp(p, "h\t", 2)) item(ud, SR_HEARD, 0, 0, 0, p + 2);
            else if (!strncmp(p, "hs\t", 3)) { char *t = strchr(p + 3, '\t'); if (t) item(ud, SR_LATELY, 0, atoi(p + 3), 0, t + 1); }
            else if (!strncmp(p, "up\t", 3)) { char *t = strchr(p + 3, '\t'); if (t) item(ud, SR_UP, atoi(p + 3), 0, 0, t + 1); }
            else if (p[0] == 'j' && p[1] && (!p[2] || p[2] == '\t')) {
                static const char K[] = "bwse";
                const char *k = strchr(K, p[1]);
                if (k) item(ud, SR_JUKE + (int)(k - K), 0, 0, 0, p[2] ? p + 3 : p + 2);
            }
            p = e + 1;
        }
        l->nin -= (size_t)(p - l->in);
        memmove(l->in, p, l->nin);
        if (l->nin == sizeof l->in - 1) l->nin = 0;
    }
    sr_flush(l);
    return ch;
}
