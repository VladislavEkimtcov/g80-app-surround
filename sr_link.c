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
    int told;
};

sr_link *sr_link_new(const char *path, int fake)
{
    sr_link *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    snprintf(l->path, sizeof l->path, "%s", path);
    l->fd = -1; l->fake = fake;
    strcpy(l->f.state, "stop"); strcpy(l->f.note, "-"); strcpy(l->f.route, "-");
    l->f.i = -1;
    return l;
}

static void drop(sr_link *l)
{
    if (l->fd >= 0) close(l->fd);
    l->fd = -1; l->nout = l->nin = 0;
}

static void fake_clear(sr_link *l) { for (int i = 0; i < l->nq; i++) free(l->q[i]); free(l->q); l->q = NULL; l->nq = 0; }

void sr_link_free(sr_link *l) { if (!l) return; drop(l); fake_clear(l); free(l->out); free(l); }
int sr_up(const sr_link *l) { return l->fake || l->fd >= 0; }

/* what surroundd would do, without sound: 200 s songs, a 7.9 s sound check */
static void fake_cmd(sr_link *l, char *s)
{
    sr_status *f = &l->f;
    char *a = strchr(s, '\t');
    if (a) *a++ = 0;
    const char *say = getenv("G80_SURROUND_SAY");           /* tests: the note after a song was seeked */
    snprintf(f->note, sizeof f->note, "%s", say && !strcmp(s, "seek") ? say : "-");
    if (!strcmp(s, "clear")) { fake_clear(l); f->qver++; f->n = 0; f->i = -1; strcpy(f->state, "stop"); }
    else if (!strcmp(s, "add") && a) {
        char **q = realloc(l->q, sizeof *q * (size_t)(l->nq + 1));
        if (q) { l->q = q; q[l->nq++] = strndup(a, strcspn(a, "\t")); f->n = l->nq; f->qver++; }
    }
    else if (!strcmp(s, "play") && a) { char *b = strchr(a, '\t'); f->i = atoi(a); f->pos = b ? atof(b + 1) : 0; f->dur = 200; strcpy(f->state, "play"); }
    else if (!strcmp(s, "toggle")) strcpy(f->state, strcmp(f->state, "play") ? "play" : "pause");
    else if (!strcmp(s, "next")) { if (f->n) f->i = (f->i + 1) % f->n; f->pos = 0; }
    else if (!strcmp(s, "prev")) { if (f->n && f->pos < 4) f->i = (f->i + f->n - 1) % f->n; f->pos = 0; }
    else if (!strcmp(s, "seek") && a) f->pos = atof(a);
    else if (!strcmp(s, "stop")) strcpy(f->state, "stop");
    else if (!strcmp(s, "shuffle") && a) f->shuffle = atoi(a);
    else if (!strcmp(s, "repeat") && a) f->repeat = atoi(a);
    else if (!strcmp(s, "check")) { strcpy(f->state, "check"); f->pos = 0; f->dur = 7.9; }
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
    char *f[11];
    int n = 0;
    for (char *t; n < 11 && (t = strsep(&s, "\t"));) f[n++] = t;
    if (n < 11) return 0;
    snprintf(st->state, sizeof st->state, "%s", f[1]);
    st->i = atoi(f[2]); st->pos = atof(f[3]); st->dur = atof(f[4]);
    st->shuffle = atoi(f[5]); st->repeat = atoi(f[6]);
    snprintf(st->route, sizeof st->route, "%s", f[7]);
    snprintf(st->note, sizeof st->note, "%s", f[8]);
    st->qver = atoi(f[9]); st->n = atoi(f[10]);
    return 1;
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
            else if (!strncmp(p, "q\t", 2)) { char *t = strchr(p + 2, '\t'); item(ud, -1, t ? atoi(t + 1) : 0, NULL); }
            else if (!strncmp(p, "qi\t", 3)) {
                char *t = strchr(p + 3, '\t');
                if (t) { t[1 + strcspn(t + 1, "\t")] = 0; item(ud, atoi(p + 3), 0, t + 1); }
            }
            p = e + 1;
        }
        l->nin -= (size_t)(p - l->in);
        memmove(l->in, p, l->nin);
        if (l->nin == sizeof l->in - 1) l->nin = 0;
    }
    while (l->nout) {
        ssize_t w = send(l->fd, l->out, l->nout, 0);
        if (w < 0) { if (errno != EAGAIN && errno != EINTR) drop(l); break; }
        l->nout -= (size_t)w;
        memmove(l->out, l->out + w, l->nout);
    }
    return ch;
}
