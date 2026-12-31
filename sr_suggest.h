/* sr_suggest.h: small, deterministic album suggestion engine ("iPod Genius for Surround").
 * Combines IDF-weighted soft tag similarity over genre & vibe affinity graphs, era decay,
 * sparse two-hop neighborhood cosine smoothing, and MMR diversity re-ranking. */
#ifndef SR_SUGGEST_H
#define SR_SUGGEST_H

#include "sr_lib.h"

typedef struct sr_suggest sr_suggest;

typedef struct {
    int album;          /* index into sr_lib.albums */
    int score;          /* 0..100 display match score */
    float raw;          /* unrounded 0..1 similarity score before MMR */
    char reason[80];    /* short human-readable explanation for UI subtitle */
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

/* Build/free the suggestion index for a loaded library (lazy-safe; O(N^2 * tags) once). */
sr_suggest *sr_suggest_new(const sr_lib *lib);
void sr_suggest_free(sr_suggest *sg);

/* Raw pairwise similarity in [0, 1] after graph smoothing (0 if invalid or i == j). */
float sr_suggest_pair_sim(const sr_suggest *sg, int a, int b);

/* Rank albums similar to one seed album (excludes seed; MMR diversified). */
int sr_suggest_similar(const sr_suggest *sg, int seed, sr_rec *out, int max);

/* Rank albums for a weighted set of seed albums (e.g. recently played). weights may be NULL (uniform). */
int sr_suggest_mix(const sr_suggest *sg, const int *seeds, const float *weights, int nseeds, sr_rec *out, int max);

/* Rank albums matching a built-in mood preset. */
int sr_suggest_mood(const sr_suggest *sg, int mood_idx, sr_rec *out, int max);

/* Rank albums matching explicit vibe and/or genre tag queries. */
int sr_suggest_tags(const sr_suggest *sg, const char *const *genres, int ngenres,
                    const char *const *vibes, int nvibes, sr_rec *out, int max);

/* Build a smooth playable song list from ranked album recommendations.
 * Chains albums by similarity and picks up to per_album songs from each. Returns song count. */
int sr_suggest_playlist(const sr_suggest *sg, const sr_rec *recs, int nrecs,
                        int *out_songs, int max_songs, int per_album, unsigned seed);

#endif
