/* sr_suggest.h: small, deterministic album suggestion engine ("iPod Genius for Surround").
 * Combines IDF-weighted soft tag similarity over genre & vibe affinity graphs, era decay,
 * sparse two-hop neighborhood cosine smoothing, and MMR diversity re-ranking. On top of it: what was listened to
 * (sr_taste.h), and the songs of a mix in their order. */
#ifndef SR_SUGGEST_H
#define SR_SUGGEST_H

#include "sr_lib.h"
#include "sr_taste.h"

typedef struct sr_suggest sr_suggest;

typedef struct {
    int album;          /* index into sr_lib.albums */
    int score;          /* 0..100 display match score */
    float raw;          /* unrounded 0..1 similarity score before MMR */
    int seed;           /* the album it is suggested for, -1: none in particular */
    char reason[80];    /* short human-readable explanation for UI subtitle: "Prog Rock · Atmospheric, Epic" */
} sr_rec;

typedef struct {
    const char *id;
    const char *name;
    const char *subtitle;
    const char *const *vibes;
    int nvibes;
    const char *const *genres;
    int ngenres;
} sr_mood;

/* Built-in car-friendly moods. */
int sr_mood_count(void);
const sr_mood *sr_mood_get(int idx);

/* Canonical taxonomy accessors (for tools / tests). */
int sr_genre_count(void);
const char *sr_genre_name(int idx);
int sr_vibe_count(void);
const char *sr_vibe_name(int idx);

/* A tag as people write it: "prog-rock" -> "Prog Rock", "rnb" -> "R&B". Returns buf. */
const char *sr_tag_label(const char *slug, char *buf, int cap);

/* Build/free the suggestion index for a loaded library (O(N^2 * tags) once). */
sr_suggest *sr_suggest_new(const sr_lib *lib);
void sr_suggest_free(sr_suggest *sg);

/* What was listened to; NULL: nothing is known. It is read at every call, so it may change, but must stay where it is. From then on albums that
 * must never be suggested are not, and those whose songs were passed over come later. */
void sr_suggest_taste(sr_suggest *sg, const sr_taste *t);

/* Raw pairwise similarity in [0, 1] after graph smoothing (0 if invalid or i == j). */
float sr_suggest_pair_sim(const sr_suggest *sg, int a, int b);

/* Rank albums similar to one seed album (excludes seed; MMR diversified). */
int sr_suggest_similar(const sr_suggest *sg, int seed, sr_rec *out, int max);

/* Rank albums for a weighted set of seed albums. weights may be NULL (uniform). fresh: what was heard lately comes later. */
int sr_suggest_mix(const sr_suggest *sg, const int *seeds, const float *weights, int nseeds, int fresh, sr_rec *out, int max);

/* For this driver: like what was heard most and last, but other albums. now: the album that plays, or -1. 0 when nothing is known yet. */
int sr_suggest_for_you(const sr_suggest *sg, int now, sr_rec *out, int max);

/* Any albums, another choice for another number: for a card without tags. */
int sr_suggest_any(const sr_suggest *sg, unsigned seed, sr_rec *out, int max);

/* Rank albums matching a built-in mood preset. */
int sr_suggest_mood(const sr_suggest *sg, int mood_idx, sr_rec *out, int max);

/* Rank albums of ten years (1970: 1970 to 1979), those like what is listened to first. */
int sr_suggest_decade(const sr_suggest *sg, int decade, sr_rec *out, int max);

/* The genre and the vibe that say most about an album, with at least two other albums on this card that have them. -1: none. */
void sr_suggest_facets(const sr_suggest *sg, int album, int *genre, int *vibe);

/* Rank albums matching arbitrary genre/vibe tag lists. */
int sr_suggest_tags(const sr_suggest *sg, const char *const *genres, int ngenres,
                    const char *const *vibes, int nvibes, sr_rec *out, int max);

/* The songs of a mix from ranked albums, in the order they play. The better match comes more often; the same artist not within four songs, the same
 * album not within six, as far as there are others; neighbours are alike. From an album: rather its title song than an interlude, nothing that was
 * heard lately while there is something else. after: the album that plays before it, or -1. formats: 1 = AC-3, 2 = DTS, 3 = both. */
int sr_suggest_songs(const sr_suggest *sg, const sr_rec *recs, int nrecs, int after, int formats,
                     int *out_songs, int max_songs, unsigned seed);
#endif
