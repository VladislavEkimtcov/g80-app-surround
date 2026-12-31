/* t_suggest.c: unit tests and CLI explorer for sr_suggest.c.
 *   t_suggest ROOT                   run built-in assertions on a synthetic tagged library
 *   t_suggest ROOT --like "Folder"   print top suggestions for an album folder
 *   t_suggest ROOT --mood ID         print top suggestions for a mood id (e.g. late-night)
 *   t_suggest ROOT --mix "Folder"    print the songs that would play after this album, and how long the choice took
 *   t_suggest ROOT --you "Folder" .. print "For You" and its mix for somebody who heard these albums, the last one last */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sr_lib.h"
#include "sr_suggest.h"
#include <time.h>
#include <math.h>

static void dump(const sr_lib *l, const sr_rec *r, int n)
{
    for (int i = 0; i < n; i++) {
        const sr_album *a = &l->albums[r[i].album];
        printf("%2d. [%3d%%] %s - %s (%d)  %s\n", i + 1, r[i].score, a->artist, a->title, a->year, r[i].reason);
    }
}

static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static void songs(const sr_lib *l, const int *s, int n)
{
    for (int i = 0; i < n; i++) {
        const sr_song *g = &l->songs[s[i]];
        printf("%2d. %s - %s  (%s, %d:%02d)\n", i + 1, l->albums[g->album].artist, g->title, l->albums[g->album].title, (int)g->secs / 60, (int)g->secs % 60);
    }
}

static int explore(const sr_lib *l, sr_suggest *sg, int c, char **v, double built)
{
    sr_rec r[30];
    int s[60], n, seed = -1;
    sr_taste t;
    if (!sr_taste_init(&t, l)) return 1;
    for (int i = 3; i < c; i++) {
        seed = sr_lib_find_album_folder(l, v[i]);
        if (seed < 0) { fprintf(stderr, "album folder not found: %s\n", v[i]); return 1; }
        for (int k = l->albums[seed].first; k < l->albums[seed].first + l->albums[seed].n; k++) { t.lately[k] = 1; t.heard[seed]++; t.last[seed] = ++t.seq; }
    }
    sr_suggest_taste(sg, &t);
    double t0 = ms();
    if (!strcmp(v[2], "--you")) { n = sr_suggest_for_you(sg, -1, r, 20); dump(l, r, n); }
    else n = sr_suggest_mix(sg, &seed, NULL, 1, 1, r, 30);
    double t1 = ms();
    n = sr_suggest_songs(sg, r, n, seed, 3, s, 60, 1);
    double t2 = ms();
    songs(l, s, n);
    printf("%d albums: index %.1f ms, albums %.1f ms, songs %.1f ms\n", l->nalbums, built, t1 - t0, t2 - t1);
    sr_taste_free(&t);
    return 0;
}

#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); printf(" (%s)\n", #x); bad = 1; } } while (0)

/* what was listened to, the facets, the songs of a mix */
static int more(const sr_lib *l, sr_suggest *sg, int prog, int space, int jazz, int metal)
{
    int bad = 0, n, g, vb, s[64];
    sr_rec r[20];
    sr_taste t;
    char b[40], line[300];
    if (!sr_taste_init(&t, l)) return 1;
    CHECK(!strcmp(sr_tag_label("prog-rock", b, sizeof b), "Prog Rock") && !strcmp(sr_tag_label("rnb", b, sizeof b), "R&B") &&
          !strcmp(sr_tag_label("late-rain-drive", b, sizeof b), "Late Rain Drive"), "labels: %s", b);
    sr_suggest_similar(sg, prog, r, 5);
    CHECK(strstr(r[0].reason, "Rock \xc2\xb7 ") && r[0].seed == prog, "reason: %s", r[0].reason);
    /* the service's lines find their album and song: the checksum is zlib's */
    CHECK(sr_suggest_for_you(sg, -1, r, 5) == 0, "for you, and nothing is known");
    sr_suggest_taste(sg, &t);
    CHECK(sr_suggest_for_you(sg, -1, r, 5) == 0, "for you, and nothing was heard");
    snprintf(line, sizeof line, "5\t0\t9\t0\t%s", l->albums[metal].folder);
    sr_taste_album(&t, l, line);
    sr_taste_album(&t, l, "7\t0\t9\t0\tNot on this card");
    sr_taste_album(&t, l, "rubbish");
    sr_taste_songs(&t, l, 9, "1 1234567890");
    CHECK(t.heard[metal] == 5 && t.last[metal] == 9 && t.seq == 9 && t.heard[prog] == 0, "an album's line");
    for (int i = 0; i < l->nsongs; i++) CHECK(!t.lately[i], "song %d", i);
    n = sr_suggest_for_you(sg, -1, r, 5);
    CHECK(n > 2 && r[0].seed == metal, "for you: n=%d", n);
    for (int i = 0; i < n; i++) CHECK(r[i].album != metal, "for you: the album itself");
    n = sr_suggest_for_you(sg, jazz, r, 5);
    for (int i = 0; i < n; i++) CHECK(r[i].album != metal && r[i].album != jazz, "for you: the album that plays");
    /* passed over: later; never: not at all, whatever is asked */
    float was = 0, is = 0;
    n = sr_suggest_similar(sg, prog, r, 20);
    for (int i = 0; i < n; i++) if (r[i].album == space) was = r[i].raw;
    t.passed[space] = 3;
    n = sr_suggest_similar(sg, prog, r, 20);
    for (int i = 0; i < n; i++) if (r[i].album == space) is = r[i].raw;
    CHECK(is > 0 && is < was - 0.1f, "passed over: %.2f, %.2f", was, is);
    t.never[space] = 1;
    n = sr_suggest_similar(sg, prog, r, 20);
    n += sr_suggest_mood(sg, 6, r + n, 20 - n);
    n += sr_suggest_decade(sg, 1970, r + n, 20 - n);
    for (int i = 0; i < n; i++) CHECK(r[i].album != space, "never");
    t.never[space] = t.passed[space] = 0;
    /* ten years, and what says most about an album */
    n = sr_suggest_decade(sg, 1970, r, 20);
    CHECK(n == 5, "the 1970s: %d", n);
    for (int i = 0; i < n; i++) CHECK(l->albums[r[i].album].year / 10 == 197, "the 1970s: %d", l->albums[r[i].album].year);
    sr_suggest_facets(sg, prog, &g, &vb);
    CHECK(g >= 0 && !strcmp(sr_genre_name(g), "prog-rock") && vb >= 0, "facets %d %d", g, vb);
    n = sr_suggest_mood(sg, 0, r, 20);                          /* Late Night Drive */
    CHECK(n > 2 && r[0].album == jazz, "late night: n=%d", n);
    for (int i = 0; i < n; i++) CHECK(r[i].album != metal, "heavy metal for a late night");
    sr_suggest_facets(sg, metal, &g, &vb);
    CHECK(g < 0 && vb < 0, "a genre nobody else has: %d %d", g, vb);
    CHECK(sr_suggest_any(sg, 3, r, 20) == l->nalbums, "any");
    /* a mix: no song twice, each album's title song or a real one first, neighbours by different artists while there are others */
    n = sr_suggest_similar(sg, prog, r, 20);
    int ns = sr_suggest_songs(sg, r, n, prog, 3, s, 64, 5), total = 0;
    for (int i = 0; i < l->nalbums; i++) if (i != prog) total += l->albums[i].n;
    CHECK(ns == total, "a mix of all songs: %d of %d", ns, total);
    for (int i = 0; i < ns; i++) for (int k = 0; k < i; k++) CHECK(s[i] != s[k], "a song twice");
    for (int i = 1; i < 4; i++) CHECK(l->albums[l->songs[s[i]].album].by != l->albums[l->songs[s[i - 1]].album].by, "the same artist at %d", i);
    CHECK(sr_suggest_songs(sg, r, n, -1, 2, s, 64, 5) == 0, "no DTS here");
    for (unsigned seed = 1; seed < 30; seed++) {                /* 01 is an intro there, 02 a real song */
        sr_rec one = { metal, 50, .5f, -1, "" };
        sr_suggest_songs(sg, &one, 1, -1, 3, s, 1, seed);
        CHECK(!strcmp(l->songs[s[0]].title, "Hammer Down"), "an interlude in a mix: %s", l->songs[s[0]].title);
    }
    t.lately[l->albums[metal].first + 1] = t.lately[l->albums[metal].first + 2] = 1;
    sr_rec one = { metal, 50, .5f, -1, "" };
    sr_suggest_songs(sg, &one, 1, -1, 3, s, 1, 1);
    CHECK(!strncmp(l->songs[s[0]].title, "Intro", 5), "heard lately: %s", l->songs[s[0]].title);
    sr_suggest_taste(sg, NULL);
    sr_taste_free(&t);
    return bad;
}

int main(int c, char **v)
{
    sr_lib l;
    if (c < 2) return 2;
    const char *root[1] = { v[1] };
    sr_lib_load(&l, root, 1, NULL);
    double t0 = ms();
    sr_suggest *sg = sr_suggest_new(&l);
    if (!sg) return 1;
    t0 = ms() - t0;
    if (c > 3 && (!strcmp(v[2], "--mix") || !strcmp(v[2], "--you"))) { int e = explore(&l, sg, c, v, t0); sr_suggest_free(sg); sr_lib_free(&l); return e; }

    sr_rec r[20];
    if (c > 3 && !strcmp(v[2], "--like")) {
        int seed = sr_lib_find_album_folder(&l, v[3]);
        if (seed < 0) { fprintf(stderr, "album folder not found: %s\n", v[3]); sr_suggest_free(sg); sr_lib_free(&l); return 1; }
        int n = sr_suggest_similar(sg, seed, r, 10);
        printf("Like %s - %s:\n", l.albums[seed].artist, l.albums[seed].title);
        dump(&l, r, n);
        sr_suggest_free(sg); sr_lib_free(&l);
        return 0;
    }
    if (c > 3 && !strcmp(v[2], "--mood")) {
        int mi = -1;
        for (int i = 0; i < sr_mood_count(); i++) if (!strcmp(sr_mood_get(i)->id, v[3])) mi = i;
        if (mi < 0) { fprintf(stderr, "unknown mood: %s\n", v[3]); sr_suggest_free(sg); sr_lib_free(&l); return 1; }
        int n = sr_suggest_mood(sg, mi, r, 10);
        printf("Mood %s:\n", sr_mood_get(mi)->name);
        dump(&l, r, n);
        sr_suggest_free(sg); sr_lib_free(&l);
        return 0;
    }

    int bad = 0;
    int prog = sr_lib_find_album_folder(&l, "Band A - Cosmic Voyage");
    int space = sr_lib_find_album_folder(&l, "Band B - Orbit Echo");
    int jazz = sr_lib_find_album_folder(&l, "Band C - Night Trio");
    int metal = sr_lib_find_album_folder(&l, "Band D - Iron Hammer");
    int sidecar = sr_lib_find_album_folder(&l, "Band E - Velvet Rain");
    int legacy = sr_lib_find_album_folder(&l, "Band F - Old Tape");

    if (prog < 0 || space < 0 || jazz < 0 || metal < 0 || sidecar < 0 || legacy < 0) {
        puts("FAIL: missing synthetic fixture albums");
        bad = 1;
    } else {
        /* 1. tags.json sidecar should populate genres & vibes when album.json lacks them */
        if (l.albums[sidecar].ngenres < 2 || l.albums[sidecar].nvibes < 2) {
            printf("FAIL: sidecar tags not loaded (g=%d v=%d)\n", l.albums[sidecar].ngenres, l.albums[sidecar].nvibes);
            bad = 1;
        }
        /* 2. legacy genre string fallback */
        if (l.albums[legacy].ngenres != 1 || strcmp(l.albums[legacy].genres[0], "rock")) {
            printf("FAIL: legacy genre fallback broken (n=%d first=%s)\n",
                   l.albums[legacy].ngenres, l.albums[legacy].ngenres ? l.albums[legacy].genres[0] : "-");
            bad = 1;
        }
        /* 3. Cosmic Voyage (prog/space, spatial/atmospheric) should match a Band B prog/space album first, not Iron Hammer */
        int n = sr_suggest_similar(sg, prog, r, 5);
        if (n < 3 || l.albums[r[0].album].by != l.albums[space].by || r[0].score < 60) {
            printf("FAIL: expected a Band B prog/space album first for Cosmic Voyage (n=%d)\n", n);
            dump(&l, r, n);
            bad = 1;
        }
        if (sr_suggest_pair_sim(sg, prog, space) <= sr_suggest_pair_sim(sg, prog, metal)) {
            puts("FAIL: pair_sim(prog, space) must exceed pair_sim(prog, metal)");
            bad = 1;
        }
        /* 4. Seed must never be suggested for itself */
        for (int i = 0; i < n; i++) if (r[i].album == prog) { puts("FAIL: seed returned"); bad = 1; }
        /* 5. Mood query: heavy-dark should pick Iron Hammer first */
        int md = -1;
        for (int i = 0; i < sr_mood_count(); i++) if (!strcmp(sr_mood_get(i)->id, "heavy-dark")) md = i;
        n = sr_suggest_mood(sg, md, r, 5);
        if (!n || r[0].album != metal) {
            puts("FAIL: heavy-dark mood should lead with Iron Hammer");
            dump(&l, r, n);
            bad = 1;
        }
        /* 6. Mood query: late-night should put jazz/sidecar ahead of metal */
        int mn = -1;
        for (int i = 0; i < sr_mood_count(); i++) if (!strcmp(sr_mood_get(i)->id, "late-night")) mn = i;
        n = sr_suggest_mood(sg, mn, r, 5);
        if (!n || r[0].album == metal) {
            puts("FAIL: late-night mood should not lead with metal");
            dump(&l, r, n);
            bad = 1;
        }
        /* 7. Multi-seed mix excludes both seeds and produces a playable playlist */
        int seeds[2] = { prog, jazz };
        n = sr_suggest_mix(sg, seeds, NULL, 2, 0, r, 4);
        for (int i = 0; i < n; i++) if (r[i].album == prog || r[i].album == jazz) { puts("FAIL: mix returned seed"); bad = 1; }
        int songs[16];
        int ns = sr_suggest_songs(sg, r, n, -1, 3, songs, 16, 42);
        if (ns < n) { printf("FAIL: playlist too short (%d < %d)\n", ns, n); bad = 1; }
        /* 8. Search finds albums by vibe tag */
        sr_hit h[16];
        int nh = sr_lib_search(&l, "nocturnal", h, 16);
        if (!nh) { puts("FAIL: search by vibe tag returned 0 hits"); bad = 1; }
        /* 9. Custom user tags still match exactly */
        const char *cv[1] = { "late-rain-drive" };
        n = sr_suggest_tags(sg, NULL, 0, cv, 1, r, 5);
        if (!n || r[0].album != sidecar) { puts("FAIL: custom tag exact match failed"); bad = 1; }
        /* 10. Diversity: same artist with 3 clones shouldn't crowd top 2 when another good artist exists */
        int clone1 = sr_lib_find_album_folder(&l, "Band B - Orbit Two");
        int clone2 = sr_lib_find_album_folder(&l, "Band B - Orbit Three");
        if (clone1 >= 0 && clone2 >= 0) {
            n = sr_suggest_similar(sg, prog, r, 5);
            int in_top2 = 0;
            for (int i = 0; i < n && i < 2; i++) if (l.albums[r[i].album].by == l.albums[space].by) in_top2++;
            if (in_top2 > 1) { puts("FAIL: MMR artist diversity allowed duplicate artist in top 2"); dump(&l, r, n); bad = 1; }
        }
        bad |= more(&l, sg, prog, space, jazz, metal);
    }
    sr_suggest_free(sg);
    sr_lib_free(&l);
    if (!bad) puts("t_suggest: ok");
    return bad;
}
