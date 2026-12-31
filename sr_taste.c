/* sr_taste.c: see sr_taste.h */
#include "sr_taste.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc32_of(const char *s)         /* zlib's */
{
    static uint32_t tab[256];
    if (!tab[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
            tab[i] = c;
        }
    uint32_t c = 0xFFFFFFFFu;
    for (; *s; s++) c = tab[(c ^ (unsigned char)*s) & 255] ^ c >> 8;
    return c ^ 0xFFFFFFFFu;
}

static const char *tail(const char *path, int parts)    /* the last so many parts of it */
{
    const char *p = path + strlen(path);
    while (p > path && (p[-1] != '/' || --parts)) p--;
    return p;
}

int sr_taste_init(sr_taste *t, const sr_lib *lib)
{
    size_t a = (size_t)lib->nalbums + 1, s = (size_t)lib->nsongs + 1;
    memset(t, 0, sizeof *t);
    t->heard = calloc(a, sizeof(int)); t->passed = calloc(a, sizeof(int)); t->last = calloc(a, sizeof(int));
    t->never = calloc(a, 1); t->lately = calloc(s, 1); t->crc = calloc(s, sizeof *t->crc);
    if (!t->heard || !t->passed || !t->last || !t->never || !t->lately || !t->crc) { sr_taste_free(t); return 0; }
    for (int i = 0; i < lib->nsongs; i++) t->crc[i] = crc32_of(tail(lib->songs[i].path, 2));
    return 1;
}

void sr_taste_free(sr_taste *t)
{
    free(t->heard); free(t->passed); free(t->last); free(t->never); free(t->lately); free(t->crc);
    memset(t, 0, sizeof *t);
}

void sr_taste_album(sr_taste *t, const sr_lib *lib, const char *line)
{
    int h, p, l, n, k = 0;
    if (sscanf(line, "%d\t%d\t%d\t%d%n", &h, &p, &l, &n, &k) != 4 || line[k] != '\t') return;
    const char *folder = line + k + 1;
    size_t len = strlen(folder);
    for (int i = 0; i < lib->nalbums; i++) {
        const char *f = tail(lib->songs[lib->albums[i].first].path, 2);        /* the folder as the service has it */
        if (strncmp(f, folder, len) || f[len] != '/') continue;
        t->heard[i] = h; t->passed[i] = p; t->last[i] = l; t->never[i] = n != 0;
    }
}

void sr_taste_songs(sr_taste *t, const sr_lib *lib, int seq, const char *line)
{
    uint32_t c[256];
    int n = 0;
    t->seq = seq;
    for (char *e; n < 256; line = e) {
        c[n] = (uint32_t)strtoul(line, &e, 10);
        if (e == line) break;
        n++;
    }
    for (int i = 0; i < lib->nsongs; i++) {
        t->lately[i] = 0;
        for (int k = 0; k < n && !t->lately[i]; k++) t->lately[i] = c[k] == t->crc[i];
    }
}
