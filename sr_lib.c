/* sr_lib.c: see sr_lib.h */
#include "sr_lib.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "g80app.h"

#define MAX_ALBUMS 2000
#define MAX_SONGS 20000

int sr_is_dts(const char *p) { size_t n = strlen(p); return n > 4 && !strcasecmp(p + n - 4, ".dts"); }
static int is_song(const char *p) { size_t n = strlen(p); return n > 4 && p[0] != '.' && (!strcasecmp(p + n - 4, ".ac3") || sr_is_dts(p)); }

static char *join(const char *a, const char *b)
{
    size_t n = strlen(a) + strlen(b) + 2;
    char *s = malloc(n);
    if (s) snprintf(s, n, "%s/%s", a, b);
    return s;
}

static void norm_str(const char *src, char *dst, size_t cap);

/* Normalize a genre/vibe tag to lowercase ASCII slug ("Prog Rock" -> "prog-rock", "R&B" -> "rnb"). */
static void norm_tag(const char *src, char *dst, size_t cap)
{
    size_t o = 0;
    int dash = 0;
    if (!cap) return;
    dst[0] = 0;
    if (!src) return;
    for (const unsigned char *p = (const unsigned char *)src; *p && o + 1 < cap; p++) {
        unsigned char c = *p;
        if (c == '&') {
            if (o + 1 < cap) { dst[o++] = 'n'; dash = 0; }
            continue;
        }
        if (isalnum(c)) {
            if (dash && o > 0 && o + 1 < cap) { dst[o++] = '-'; dash = 0; }
            if (o + 1 < cap) dst[o++] = (char)tolower(c);
        } else if (c == ' ' || c == '-' || c == '_' || c == '/') {
            if (o > 0) dash = 1;
        }
    }
    while (o > 0 && dst[o - 1] == '-') o--;
    dst[o] = 0;
}

static void tag_add(char ***arr, int *n, const char *raw)
{
    char slug[48];
    if (*n >= SR_MAX_TAGS) return;
    norm_tag(raw, slug, sizeof slug);
    if (!slug[0]) return;
    for (int i = 0; i < *n; i++) if (!strcmp((*arr)[i], slug)) return;
    char **m = realloc(*arr, sizeof *m * (size_t)(*n + 1));
    if (!m) return;
    *arr = m;
    char *cp = strdup(slug);
    if (!cp) return;
    (*arr)[(*n)++] = cp;
}

static void tags_from_json(const g80j *a, char ***arr, int *n)
{
    if (g80j_kind(a) != G80J_ARR) return;
    size_t len = g80j_len(a);
    for (size_t i = 0; i < len && *n < SR_MAX_TAGS; i++) {
        const char *s = g80j_str(g80j_at(a, i), NULL);
        if (s && s[0]) tag_add(arr, n, s);
    }
}

static void tags_from_legacy_genre(const char *genre, char ***arr, int *n)
{
    if (!genre || !genre[0]) return;
    char buf[160];
    snprintf(buf, sizeof buf, "%s", genre);
    char *p = buf;
    while (*p && *n < SR_MAX_TAGS) {
        while (*p == ' ' || *p == ',' || *p == '/' || *p == ';') p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != ',' && *p != '/' && *p != ';') p++;
        if (*p) *p++ = 0;
        char slug[48];
        norm_tag(start, slug, sizeof slug);
        if (!slug[0]) continue;
        if (!strcmp(slug, "alternative")) tag_add(arr, n, "alt-rock");
        else if (!strcmp(slug, "metal")) tag_add(arr, n, "heavy-metal");
        else if (!strcmp(slug, "rap")) tag_add(arr, n, "hip-hop");
        else if (!strcmp(slug, "r-b")) tag_add(arr, n, "rnb");
        else tag_add(arr, n, slug);
    }
}

static void free_tags(char **arr, int n)
{
    for (int i = 0; i < n; i++) free(arr[i]);
    free(arr);
}

/* A name for comparing: small letters and digits. A folder cannot be called "Where? Volume 1: Here": its name has '-' there. */
static void tag_key(const char *src, char *dst, size_t cap)
{
    char t[256];
    size_t o = 0;
    norm_str(src, t, sizeof t);
    for (const char *p = t; *p && o + 4 < cap; p++) {
        if (*p == '&') { memcpy(dst + o, "and", 3); o += 3; }
        else if (isalnum((unsigned char)*p) || (*p & 0x80)) dst[o++] = *p;
    }
    dst[o] = 0;
}

static int tag_entry_matches(const char *key_name, const g80j *entry, const char *folder_norm, const char *aa_norm)
{
    char kn[256];
    tag_key(key_name, kn, sizeof kn);
    if (kn[0] && (!strcmp(kn, folder_norm) || !strcmp(kn, aa_norm))) return 1;
    const g80j *al = g80j_get(entry, "aliases");
    if (g80j_kind(al) == G80J_ARR) {
        size_t len = g80j_len(al);
        for (size_t i = 0; i < len; i++) {
            const char *s = g80j_str(g80j_at(al, i), NULL);
            if (!s) continue;
            tag_key(s, kn, sizeof kn);
            if (kn[0] && (!strcmp(kn, folder_norm) || !strcmp(kn, aa_norm))) return 1;
        }
    }
    return 0;
}

static void apply_tags_overlay(sr_album *a, const g80j *tags_map)
{
    if (!tags_map || g80j_kind(tags_map) != G80J_OBJ) return;
    char aa_raw[520], fn[256], aan[256];
    snprintf(aa_raw, sizeof aa_raw, "%s - %s", a->artist ? a->artist : "", a->title ? a->title : "");
    tag_key(a->folder, fn, sizeof fn);
    tag_key(aa_raw, aan, sizeof aan);
    size_t len = g80j_len(tags_map);
    for (size_t i = 0; i < len; i++) {
        const char *k = g80j_key_at(tags_map, i);
        const g80j *e = g80j_get(tags_map, k);
        if (!k || g80j_kind(e) != G80J_OBJ) continue;
        if (!tag_entry_matches(k, e, fn, aan)) continue;
        if (!a->ngenres) tags_from_json(g80j_get(e, "genres"), &a->genres, &a->ngenres);
        if (!a->nvibes) tags_from_json(g80j_get(e, "vibes"), &a->vibes, &a->nvibes);
        if (!a->year) a->year = (int)g80j_getn(e, "year", 0);
        if (!a->genre || !a->genre[0]) {
            const char *g = g80j_gets(e, "genre", "");
            if (g[0]) { free(a->genre); a->genre = strdup(g); }
        }
        break;
    }
}

/* "The Doors" sorts under D */
static const char *key(const char *s)
{
    if (!strncasecmp(s, "the ", 4)) s += 4;
    while (*s && !isalnum((unsigned char)*s) && !(*s & 0x80)) s++;
    return s;
}

static const sr_lib *S;
static int cmp_album(const void *a, const void *b)
{
    const sr_album *x = a, *y = b;
    int c = strcasecmp(key(x->artist), key(y->artist));
    if (!c) c = x->year - y->year;
    return c ? c : strcasecmp(x->title, y->title);
}
static int cmp_title(const void *a, const void *b)
{
    const sr_album *x = &S->albums[*(const int *)a], *y = &S->albums[*(const int *)b];
    int c = strcasecmp(key(x->title), key(y->title));
    return c ? c : *(const int *)a - *(const int *)b;
}
static int cmp_new(const void *a, const void *b)
{
    const sr_album *x = &S->albums[*(const int *)a], *y = &S->albums[*(const int *)b];
    return x->added != y->added ? x->added < y->added ? 1 : -1 : *(const int *)a - *(const int *)b;
}
static int cmp_song(const void *a, const void *b)
{
    const sr_song *x = &S->songs[*(const int *)a], *y = &S->songs[*(const int *)b];
    int c = strcasecmp(key(x->title), key(y->title));
    return c ? c : *(const int *)a - *(const int *)b;
}
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

typedef struct { sr_album a; sr_song *s; } raw_album;

static void add_song(raw_album *r, const char *title, const char *file, double secs)
{
    sr_song *n = realloc(r->s, sizeof *n * (size_t)(r->a.n + 1));
    if (!n) return;
    r->s = n;
    n = &r->s[r->a.n];
    memset(n, 0, sizeof *n);
    int plain = 1;
    for (const char *c = file; *c; c++) plain &= (unsigned char)*c < 0x80 && *c != '?';
    if (!plain) n->path = g80_find_file(r->a.dir, file);        /* an accent: the unit spells it another way. Only then: each look at a file costs time */
    if (!n->path) n->path = join(r->a.dir, file);
    n->title = strdup(title);
    n->secs = secs;
    n->no = ++r->a.n;
}

/* "03 So What.ac3" -> "So What" */
static void name_of(const char *file, char *out, size_t len)
{
    const char *p = file;
    while (isdigit((unsigned char)*p)) p++;
    if (p == file || p - file > 3) p = file;
    while (*p == ' ' || *p == '-' || *p == '.' || *p == '_') p++;
    snprintf(out, len, "%s", *p ? p : file);
    char *d = strrchr(out, '.');
    if (d && d > out) *d = 0;
}

/* What readdir says is not UTF-8, and such text stops all drawing. The unit gives an accent as its one Latin-1 byte ("Caf\xe9"), Korean as pairs of
 * bytes: the accent is put right, the rest is a '?'. */
static void clean(char *t, size_t max)
{
    char *in = strdup(t);
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; p && *p && o + 4 < max;) {
        int n = *p < 0x80 ? 1 : *p >= 0xC2 && *p < 0xE0 ? 2 : *p >= 0xE0 && *p < 0xF0 ? 3 : *p >= 0xF0 && *p < 0xF5 ? 4 : 0, k = 1;
        while (k < n && (p[k] & 0xC0) == 0x80) k++;
        if ((n == 3 && ((p[0] == 0xE0 && p[1] < 0xA0) || (p[0] == 0xED && p[1] > 0x9F))) || (n == 4 && ((p[0] == 0xF0 && p[1] < 0x90) || (p[0] == 0xF4 && p[1] > 0x8F)))) n = 0;
        if (n && k == n) { memcpy(t + o, p, (size_t)n); o += (size_t)n; p += n; }
        else if (*p >= 0xA1 && p[1] < 0x80) { t[o++] = (char)(0xC0 | *p >> 6); t[o++] = (char)(0x80 | (*p & 0x3F)); p++; }
        else { t[o++] = '?'; p += p[1] >= 0x80 ? 2 : 1; }
    }
    if (in) t[o] = 0;
    free(in);
}

static int load_album(raw_album *r, const char *dir, const char *folder, const g80j *const *tags, int ntags)
{
    memset(r, 0, sizeof *r);
    r->a.dir = strdup(dir);
    char fbuf[256];
    snprintf(fbuf, sizeof fbuf, "%.255s", folder);
    clean(fbuf, sizeof fbuf);
    r->a.folder = strdup(fbuf);
    char *p = join(dir, "album.json"), *txt = NULL;
    size_t len = 0;
    if (p) txt = g80_read_file(p, 1 << 20, &len);
    free(p);
    g80j *j = txt ? g80j_parse(txt, len, NULL, 0) : NULL;
    free(txt);
    const g80j *t = g80j_get(j, "tracks");
    for (size_t i = 0; i < g80j_len(t); i++) {
        const g80j *x = g80j_at(t, i);
        const char *f = g80j_gets(x, "file", "");
        if (!is_song(f) || strchr(f, '/')) continue;
        add_song(r, g80j_gets(x, "title", f), f, g80j_getn(x, "secs", 0));
    }
    char artist[256], title[256];
    snprintf(artist, sizeof artist, "%.255s", folder);
    snprintf(title, sizeof title, "%.255s", folder);
    char *dash = strstr(artist, " - ");
    if (dash) { *dash = 0; snprintf(title, sizeof title, "%.255s", folder + (dash - artist) + 3); }
    clean(artist, sizeof artist); clean(title, sizeof title);
    r->a.artist = strdup(g80j_gets(j, "artist", dash ? artist : "Unknown artist"));
    r->a.title = strdup(g80j_gets(j, "album", title));
    r->a.genre = strdup(g80j_gets(j, "genre", ""));
    r->a.year = (int)g80j_getn(j, "year", 0);
    tags_from_json(g80j_get(j, "genres"), &r->a.genres, &r->a.ngenres);
    tags_from_json(g80j_get(j, "vibes"), &r->a.vibes, &r->a.nvibes);
    g80j_free(j);
    for (int i = 0; i < ntags; i++) apply_tags_overlay(&r->a, tags[i]);
    if (!r->a.ngenres && r->a.genre && r->a.genre[0])
        tags_from_legacy_genre(r->a.genre, &r->a.genres, &r->a.ngenres);
    if ((!r->a.genre || !r->a.genre[0]) && r->a.ngenres > 0) {
        free(r->a.genre);
        r->a.genre = strdup(r->a.genres[0]);
    }
    if (!r->a.n) {
        DIR *d = opendir(dir);
        char **names = NULL;
        int n = 0;
        for (struct dirent *e; d && (e = readdir(d)) && n < 999;)
            if (is_song(e->d_name)) {
                char **m = realloc(names, sizeof *m * (size_t)(n + 1));
                if (!m) break;
                names = m;
                names[n++] = strdup(e->d_name);
            }
        if (d) closedir(d);
        if (n) qsort(names, (size_t)n, sizeof *names, cmp_str);
        for (int i = 0; i < n; i++) { name_of(names[i], title, sizeof title); clean(title, sizeof title); add_song(r, title, names[i], 0); free(names[i]); }
        free(names);
    }
    return r->a.n;
}

/* When the folder came to the card. On FAT the kernel gives the time it was made as st_ctime (seen on the unit's 2.6.37), and it stays when a computer puts
 * a new flow.bin in (Linux alone moves it); st_mtime need not. A folder without that time (1980) has only st_mtime. */
static long long added(const struct stat *st)
{
#ifdef __APPLE__
    long long t = st->st_birthtime;
#else
    long long t = st->st_ctime;
#endif
    return t < 347155200 ? (long long)st->st_mtime : t;         /* 1981 */
}

static void free_raw(raw_album *r)
{
    for (int i = 0; i < r->a.n; i++) { free(r->s[i].title); free(r->s[i].path); }
    free(r->s); free(r->a.dir); free(r->a.folder); free(r->a.title); free(r->a.artist); free(r->a.genre);
    free_tags(r->a.genres, r->a.ngenres);
    free_tags(r->a.vibes, r->a.nvibes);
}

static g80j *load_root_tags(const char *root)
{
    char *p = join(root, "tags.json");
    if (!p) return NULL;
    size_t len = 0;
    char *txt = g80_read_file(p, 1 << 20, &len);
    free(p);
    if (!txt) return NULL;
    g80j *j = g80j_parse(txt, len, NULL, 0);
    free(txt);
    return j;
}

static const g80j *albums_of(const g80j *tags)
{
    const g80j *m = g80j_get(tags, "albums");
    return m && g80j_kind(m) == G80J_OBJ ? m : tags;
}

typedef struct { raw_album *v; int n, songs; } raw_list;

/* The albums of one folder. store: it is the Jukebox: what the list has already is only marked. */
static void load_root(raw_list *l, const char *root, const g80j *const *tags, int ntags, int store)
{
    struct stat st;
    DIR *d = opendir(root);
    for (struct dirent *e; d && (e = readdir(d)) && l->n < MAX_ALBUMS && l->songs < MAX_SONGS;) {
        if (e->d_name[0] == '.') continue;
        char *p = g80_find_file(root, e->d_name);
        int have = 0;
        if (store) {
            char f[256];
            snprintf(f, sizeof f, "%.255s", e->d_name);
            clean(f, sizeof f);
            for (int i = 0; i < l->n; i++) if (l->v[i].a.card && !strcmp(l->v[i].a.folder, f)) have = l->v[i].a.jb = 1;
        }
        if (!have && p && !stat(p, &st) && S_ISDIR(st.st_mode)) {
            raw_album *m = realloc(l->v, sizeof *m * (size_t)(l->n + 1)), *r = &m[l->n];
            const g80j *t[17];
            g80j *own = NULL;
            int nt = 0;
            if (!m) { free(p); continue; }
            l->v = m;
            while (nt < ntags && nt < 16) { t[nt] = tags[nt]; nt++; }
            if (store && (own = load_root_tags(p))) t[nt++] = albums_of(own);       /* what the card said about it when it was stored */
            if (load_album(r, p, e->d_name, t, nt)) {
                r->a.added = store ? (long long)st.st_mtime : added(&st);           /* sr_store.c has put it there */
                r->a.card = !store; r->a.jb = store;
                l->songs += r->a.n; l->n++;
            } else free_raw(r);
            g80j_free(own);
        }
        free(p);
    }
    if (d) closedir(d);
}

void sr_lib_load(sr_lib *l, const char *const *roots, int nroots, const char *store)
{
    memset(l, 0, sizeof *l);
    raw_list rl = { NULL, 0, 0 };
    struct { dev_t d; ino_t i; } seen[16];
    g80j *tree[16];
    const g80j *map[16];
    int nseen = 0, ntree = 0;
    for (int k = 0; k < nroots; k++) {
        struct stat st;
        if (stat(roots[k], &st) || !S_ISDIR(st.st_mode)) continue;
        int dup = 0;
        for (int i = 0; i < nseen; i++) dup |= seen[i].d == st.st_dev && seen[i].i == st.st_ino;
        if (dup || nseen == 16) continue;
        seen[nseen].d = st.st_dev; seen[nseen++].i = st.st_ino;
        g80j *t = load_root_tags(roots[k]);
        const g80j *m = t ? albums_of(t) : NULL;
        load_root(&rl, roots[k], &m, t != NULL, 0);
        if (t) { tree[ntree] = t; map[ntree++] = m; }
    }
    if (store) load_root(&rl, store, map, ntree, 1);
    for (int i = 0; i < ntree; i++) g80j_free(tree[i]);
    raw_album *raw = rl.v;
    int n = rl.n, total = rl.songs;
    if (n) qsort(raw, (size_t)n, sizeof *raw, cmp_album);          /* sr_album is the first member */
    l->albums = calloc((size_t)n + 1, sizeof *l->albums);
    l->songs = calloc((size_t)total + 1, sizeof *l->songs);
    l->artists = calloc((size_t)n + 1, sizeof *l->artists);
    l->by_title = calloc((size_t)n + 1, sizeof(int));
    l->by_new = calloc((size_t)n + 1, sizeof(int));
    l->song_az = calloc((size_t)total + 1, sizeof(int));
    for (int i = 0; i < n; i++) {
        sr_album *a = &l->albums[i];
        *a = raw[i].a;
        a->first = l->nsongs;
        for (int s = 0; s < a->n; s++) { raw[i].s[s].album = i; l->songs[l->nsongs++] = raw[i].s[s]; }
        free(raw[i].s);
        if (!l->nartists || strcasecmp(l->artists[l->nartists - 1].name, a->artist)) l->artists[l->nartists++].name = a->artist;
        a->by = l->nartists - 1;
        l->artists[a->by].n++;
        l->by_title[i] = l->by_new[i] = i;
    }
    l->nalbums = n;
    free(raw);
    for (int i = 0; i < l->nsongs; i++) l->song_az[i] = i;
    S = l;
    qsort(l->by_title, (size_t)n, sizeof(int), cmp_title);
    qsort(l->song_az, (size_t)l->nsongs, sizeof(int), cmp_song);
    /* old is what is old beside the newest album, not beside the clock: the unit's can be years off */
    qsort(l->by_new, (size_t)n, sizeof(int), cmp_new);
    while (l->nnew < n && l->nnew < SR_NEW_MAX && l->albums[l->by_new[0]].added - l->albums[l->by_new[l->nnew]].added <= SR_NEW_DAYS * 86400LL) l->nnew++;
}

void sr_lib_free(sr_lib *l)
{
    for (int i = 0; i < l->nsongs; i++) { free(l->songs[i].title); free(l->songs[i].path); }
    for (int i = 0; i < l->nalbums; i++) {
        free(l->albums[i].dir); free(l->albums[i].folder); free(l->albums[i].title);
        free(l->albums[i].artist); free(l->albums[i].genre);
        free_tags(l->albums[i].genres, l->albums[i].ngenres);
        free_tags(l->albums[i].vibes, l->albums[i].nvibes);
    }
    free(l->albums); free(l->songs); free(l->artists); free(l->by_title); free(l->by_new); free(l->song_az);
    memset(l, 0, sizeof *l);
}

static const char *in_album(const char *path)            /* "folder/song.ac3" */
{
    const char *p = strrchr(path, '/');
    while (p && p > path && p[-1] != '/') p--;
    return p ? p : path;
}

int sr_lib_find(const sr_lib *l, const char *path, int hint)
{
    if (hint >= 0 && hint < l->nsongs && !strcmp(l->songs[hint].path, path)) return hint;
    for (int i = 0; i < l->nsongs; i++) if (!strcmp(l->songs[i].path, path)) return i;
    const char *t = in_album(path);
    if (*t) for (int i = 0; i < l->nsongs; i++) if (!strcmp(in_album(l->songs[i].path), t)) return i;
    return -1;
}

int sr_lib_find_album_folder(const sr_lib *l, const char *folder)
{
    if (!folder || !folder[0]) return -1;
    for (int i = 0; i < l->nalbums; i++)
        if (l->albums[i].folder && !strcasecmp(l->albums[i].folder, folder)) return i;
    return -1;
}

/* ---------------------------------------------------------------- live search */
static char fold_latin1(unsigned char c)
{
    if (c >= 0x80 && c <= 0x85) return 'a';
    if (c == 0x87) return 'c';
    if (c >= 0x88 && c <= 0x8b) return 'e';
    if (c >= 0x8c && c <= 0x8f) return 'i';
    if (c == 0x91) return 'n';
    if ((c >= 0x92 && c <= 0x96) || c == 0x98) return 'o';
    if (c >= 0x99 && c <= 0x9c) return 'u';
    if (c == 0x9d) return 'y';
    if (c >= 0xa0 && c <= 0xa5) return 'a';
    if (c == 0xa7) return 'c';
    if (c >= 0xa8 && c <= 0xab) return 'e';
    if (c >= 0xac && c <= 0xaf) return 'i';
    if (c == 0xb1) return 'n';
    if ((c >= 0xb2 && c <= 0xb6) || c == 0xb8) return 'o';
    if (c >= 0xb9 && c <= 0xbc) return 'u';
    if (c == 0xbd || c == 0xbf) return 'y';
    return 0;
}

static void norm_str(const char *src, char *dst, size_t cap)
{
    size_t o = 0;
    int sp = 0;
    if (!cap) return;
    if (!src) { dst[0] = 0; return; }
    for (const unsigned char *p = (const unsigned char *)src; *p && o + 1 < cap;) {
        unsigned char c = *p;
        /* typed without them: "dont" finds "Don't", "rem" finds "R.E.M.", "jay z" finds "Jay-Z" */
        if (c == '\'' || c == '.' || c == '"') { p++; continue; }
        if (c == 0xe2 && p[1] == 0x80 && p[2] >= 0x98 && p[2] <= 0x9d) { p += 3; continue; }
        if (isspace(c) || c == '-' || c == '/') { sp = o > 0; p++; continue; }
        if (c == 0xe2 && p[1] == 0x80 && p[2] >= 0x90 && p[2] <= 0x94) { sp = o > 0; p += 3; continue; }
        if (sp) {
            if (o + 2 >= cap) break;
            dst[o++] = ' ';
            sp = 0;
        }
        if (c == 0xc3 && p[1]) {
            char f = fold_latin1(p[1]);
            if (f) { dst[o++] = f; p += 2; }
            else if (o + 2 < cap) { dst[o++] = (char)p[0]; dst[o++] = (char)p[1]; p += 2; }
            else break;
        } else if (c < 0x80) {
            dst[o++] = (char)tolower(c);
            p++;
        } else {
            size_t len = (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 1;
            size_t k = 0;
            while (k < len && p[k]) k++;
            if (o + k >= cap) break;
            memcpy(dst + o, p, k);
            o += k;
            p += k;
        }
    }
    dst[o] = 0;
}

static int match_pos(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    if (!nl) return 3;
    if (!strncmp(hay, needle, nl)) return 0;
    if (!strncmp(hay, "the ", 4) && !strncmp(hay + 4, needle, nl)) return 0;
    for (const char *p = strstr(hay, needle); p; p = strstr(p + 1, needle))
        if (p == hay || !isalnum((unsigned char)p[-1])) return 1;
    return strstr(hay, needle) ? 2 : 3;
}

static int all_toks(const char *hay, char *const *toks, int ntoks)
{
    for (int i = 0; i < ntoks; i++) if (!strstr(hay, toks[i])) return 0;
    return 1;
}

static const char *hit_name(const sr_hit *h)
{
    if (h->kind == SR_HIT_ARTIST) return S->artists[h->idx].name;
    if (h->kind == SR_HIT_ALBUM) return S->albums[h->idx].title;
    return S->songs[h->idx].title;
}

static int cmp_hit(const void *a, const void *b)
{
    const sr_hit *x = a, *y = b;
    if (x->score != y->score) return x->score - y->score;
    int c = strcasecmp(key(hit_name(x)), key(hit_name(y)));
    if (c) return c;
    return x->kind != y->kind ? x->kind - y->kind : x->idx - y->idx;
}

int sr_lib_search(const sr_lib *l, const char *query, sr_hit *out, int max)
{
    char qn[128], qb[128], *toks[8];
    int ntoks = 0, n = 0;
    if (!out || max <= 0) return 0;
    norm_str(query, qn, sizeof qn);
    if (!qn[0]) return 0;
    snprintf(qb, sizeof qb, "%s", qn);
    for (char *s = qb; *s && ntoks < 8;) {
        while (*s == ' ') s++;
        if (!*s) break;
        toks[ntoks++] = s;
        while (*s && *s != ' ') s++;
        if (*s) *s++ = 0;
    }
    if (!ntoks) return 0;
    char t[320], hay[768], raw[768];
    for (int i = 0; i < l->nartists && n < max; i++) {
        norm_str(l->artists[i].name, t, sizeof t);
        if (all_toks(t, toks, ntoks)) {
            int k = match_pos(t, qn);
            if (k == 3) k = 2;
            out[n++] = (sr_hit){ SR_HIT_ARTIST, i, k * 10 + SR_HIT_ARTIST };
        }
    }
    for (int i = 0; i < l->nalbums && n < max; i++) {
        const sr_album *a = &l->albums[i];
        norm_str(a->title, t, sizeof t);
        int pos = 0;
        if (a->year) pos = snprintf(raw, sizeof raw, "%s %s %s %d", a->title, a->artist, a->genre, a->year);
        else pos = snprintf(raw, sizeof raw, "%s %s %s", a->title, a->artist, a->genre);
        for (int g = 0; g < a->ngenres && pos > 0 && pos < (int)sizeof raw - 2; g++)
            pos += snprintf(raw + pos, sizeof raw - (size_t)pos, " %s", a->genres[g]);
        for (int v = 0; v < a->nvibes && pos > 0 && pos < (int)sizeof raw - 2; v++)
            pos += snprintf(raw + pos, sizeof raw - (size_t)pos, " %s", a->vibes[v]);
        norm_str(raw, hay, sizeof hay);
        if (all_toks(hay, toks, ntoks)) {
            int k = match_pos(t, qn);
            if (k == 3 && all_toks(t, toks, ntoks)) k = 2;
            out[n++] = (sr_hit){ SR_HIT_ALBUM, i, k * 10 + SR_HIT_ALBUM };
        }
    }
    for (int i = 0; i < l->nsongs && n < max; i++) {
        const sr_song *g = &l->songs[i];
        const sr_album *a = &l->albums[g->album];
        norm_str(g->title, t, sizeof t);
        snprintf(raw, sizeof raw, "%s %s %s", g->title, a->artist, a->title);
        norm_str(raw, hay, sizeof hay);
        if (all_toks(hay, toks, ntoks)) {
            int k = match_pos(t, qn);
            if (k == 3 && all_toks(t, toks, ntoks)) k = 2;
            out[n++] = (sr_hit){ SR_HIT_SONG, i, k * 10 + SR_HIT_SONG };
        }
    }
    S = l;
    if (n > 1) qsort(out, (size_t)n, sizeof *out, cmp_hit);
    return n;
}
