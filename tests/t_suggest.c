/* t_suggest.c: unit tests and CLI explorer for sr_suggest.c.
 *   t_suggest ROOT                   run built-in assertions on a synthetic tagged library
 *   t_suggest ROOT --like "Folder"   print top suggestions for an album folder
 *   t_suggest ROOT --mood ID         print top suggestions for a mood id (e.g. late-night) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sr_lib.h"
#include "sr_suggest.h"

static void dump(const sr_lib *l, const sr_rec *r, int n)
{
    for (int i = 0; i < n; i++) {
        const sr_album *a = &l->albums[r[i].album];
        printf("%2d. [%3d%%] %s - %s (%d)  %s\n", i + 1, r[i].score, a->artist, a->title, a->year, r[i].reason);
    }
}

int main(int c, char **v)
{
    sr_lib l;
    if (c < 2) return 2;
    const char *root[1] = { v[1] };
    sr_lib_load(&l, root, 1);
    sr_suggest *sg = sr_suggest_new(&l);
    if (!sg) return 1;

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
        n = sr_suggest_mix(sg, seeds, NULL, 2, r, 4);
        for (int i = 0; i < n; i++) if (r[i].album == prog || r[i].album == jazz) { puts("FAIL: mix returned seed"); bad = 1; }
        int songs[16];
        int ns = sr_suggest_playlist(sg, r, n, songs, 16, 2, 42);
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
    }
    sr_suggest_free(sg);
    sr_lib_free(&l);
    if (!bad) puts("t_suggest: ok");
    return bad;
}
