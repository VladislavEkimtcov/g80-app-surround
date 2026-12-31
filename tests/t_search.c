/* t_search.c: the search of sr_lib.c.  t_search ROOT        the checks (a library made by test.sh)
 *                                      t_search ROOT QUERY  the first hits, to look at a real library
 *                                      t_search ROOT --paths  every song: its path must open (exit 1 = one does not)
 *                                      t_search ROOT --new  the new albums, newest first */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "sr_lib.h"

static const char *name(const sr_lib *l, const sr_hit *h)
{
    return h->kind == SR_HIT_ARTIST ? l->artists[h->idx].name : h->kind == SR_HIT_ALBUM ? l->albums[h->idx].title : l->songs[h->idx].title;
}

int main(int c, char **v)
{
    sr_lib l;
    static sr_hit h[4000];
    const char *root[1] = { v[1] };
    int bad = 0;
    sr_lib_load(&l, root, 1, NULL);
    if (c > 2 && !strcmp(v[2], "--paths")) {
        for (int i = 0; i < l.nsongs; i++) {
            int no = access(l.songs[i].path, R_OK) != 0;
            bad += no;
            if (no || l.nsongs < 20) printf("%s %s = %s\n", no ? "MISSING" : "ok", l.songs[i].title, l.songs[i].path);
        }
        printf("%d songs, %d missing\n", l.nsongs, bad);
        return bad || !l.nsongs;
    }
    if (c > 2 && !strcmp(v[2], "--new")) {
        for (int i = 0; i < l.nnew; i++) puts(l.albums[l.by_new[i]].title);
        return 0;
    }
    if (c > 2) {
        int n = sr_lib_search(&l, v[2], h, 4000);
        printf("%s: %d\n", v[2], n);
        for (int i = 0; i < n && i < 6; i++) printf("   %s %s\n", h[i].kind == 0 ? "artist" : h[i].kind == 1 ? "album " : "song  ", name(&l, &h[i]));
        return 0;
    }
    static const char *const T[][2] = {                     /* query, the first hit ("" = none) */
        { "dont stop", "Don't Stop" }, { "DON'T STOP", "Don't Stop" }, { "rem", "R.E.M." }, { "R.E.M.", "R.E.M." }, { "jay z", "Jay-Z" },
        { "ac/dc", "AC/DC" }, { "ac dc", "AC/DC" }, { "beyonce", "Beyonc\xc3\xa9" }, { "wall", "The Wall" }, { "gauguin", "" }, { " ", "" }, { "", "" },
        { "rem dont", "Don't Stop" } };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        int n = sr_lib_search(&l, T[i][0], h, 4000);
        const char *got = n ? name(&l, &h[0]) : "";
        if (strcmp(got, T[i][1])) { printf("FAIL search \"%s\": \"%s\", not \"%s\"\n", T[i][0], got, T[i][1]); bad = 1; }
    }
    if (sr_lib_search(&l, "s", h, 2) > 2) { puts("FAIL: more hits than asked for"); bad = 1; }
    sr_lib_free(&l);
    return bad;
}
