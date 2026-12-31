/* sr_suggest.c: see sr_suggest.h */
#include "sr_suggest.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---------------------------------------------------------------- canonical taxonomy */
static const char *const GENRES[] = {
    /* rock */
    "rock", "classic-rock", "prog-rock", "space-rock", "psychedelic-rock", "art-rock",
    "hard-rock", "southern-rock", "blues-rock", "soft-rock", "yacht-rock", "garage-rock", "jam-rock",
    /* alt / punk / heavy */
    "alt-rock", "grunge", "post-punk", "new-wave", "britpop", "punk-rock", "pop-punk",
    "heavy-metal", "nu-metal", "industrial", "industrial-metal", "experimental",
    /* pop */
    "pop", "synth-pop", "sophisti-pop", "art-pop", "dance-pop", "hyperpop", "pop-rock",
    "disco", "nu-disco", "easy-listening",
    /* electronic */
    "electronic", "ambient", "downtempo", "trance", "big-beat", "trip-hop", "new-age", "krautrock",
    /* jazz */
    "jazz", "modal-jazz", "hard-bop", "jazz-fusion", "cool-jazz", "smooth-jazz",
    /* groove / roots */
    "funk", "soul", "philly-soul", "rnb", "hip-hop", "blues", "reggae", "dub",
    "country", "americana", "folk", "acoustic",
    /* screen / orchestral / world */
    "soundtrack", "score", "classical", "orchestral", "lounge", "latin", "world",
    "russian-rock", "russian-pop", "live"
};
#define N_GENRES ((int)(sizeof GENRES / sizeof *GENRES))

static const char *const VIBES[] = {
    /* energy & drive */
    "driving", "high-energy", "upbeat", "laid-back", "chill", "meditative",
    /* mood & darkness */
    "dark", "melancholic", "moody", "warm", "sunny", "euphoric", "dramatic", "rebellious",
    /* atmosphere & space */
    "atmospheric", "spatial", "hypnotic", "psychedelic", "cinematic", "nocturnal", "epic",
    /* groove & texture */
    "groovy", "funky", "danceable", "heavy", "raw", "polished", "intimate",
    "soulful", "virtuosic", "playful", "nostalgic", "anthemic", "experimental", "smooth", "acoustic"
};
#define N_VIBES ((int)(sizeof VIBES / sizeof *VIBES))

typedef struct { const char *a, *b; float w; } aff_pair;

static const aff_pair GENRE_AFF[] = {
    /* rock base bridges (soft fallback for untagged legacy "Rock") */
    { "rock", "classic-rock", 0.62f }, { "rock", "prog-rock", 0.50f }, { "rock", "art-rock", 0.50f },
    { "rock", "hard-rock", 0.58f }, { "rock", "alt-rock", 0.56f }, { "rock", "southern-rock", 0.55f },
    { "rock", "blues-rock", 0.55f }, { "rock", "pop-rock", 0.58f }, { "rock", "soft-rock", 0.50f },
    { "rock", "psychedelic-rock", 0.48f }, { "rock", "space-rock", 0.44f }, { "rock", "garage-rock", 0.50f },
    { "rock", "jam-rock", 0.48f }, { "rock", "russian-rock", 0.58f }, { "rock", "grunge", 0.45f },
    /* prog / psych / space / art */
    { "prog-rock", "art-rock", 0.78f }, { "prog-rock", "space-rock", 0.72f }, { "prog-rock", "psychedelic-rock", 0.62f },
    { "prog-rock", "classic-rock", 0.52f }, { "prog-rock", "krautrock", 0.58f }, { "prog-rock", "jazz-fusion", 0.50f },
    { "space-rock", "psychedelic-rock", 0.76f }, { "space-rock", "krautrock", 0.68f }, { "space-rock", "ambient", 0.46f },
    { "space-rock", "hard-rock", 0.40f }, { "psychedelic-rock", "art-rock", 0.54f }, { "psychedelic-rock", "garage-rock", 0.48f },
    { "psychedelic-rock", "blues-rock", 0.50f }, { "psychedelic-rock", "classic-rock", 0.56f },
    { "art-rock", "new-wave", 0.62f }, { "art-rock", "post-punk", 0.58f }, { "art-rock", "art-pop", 0.70f },
    { "art-rock", "experimental", 0.56f }, { "art-rock", "classic-rock", 0.46f },
    /* classic / southern / blues / soft / yacht */
    { "classic-rock", "hard-rock", 0.58f }, { "classic-rock", "southern-rock", 0.64f }, { "classic-rock", "blues-rock", 0.64f },
    { "classic-rock", "soft-rock", 0.54f }, { "classic-rock", "pop-rock", 0.58f }, { "classic-rock", "yacht-rock", 0.48f },
    { "southern-rock", "blues-rock", 0.72f }, { "southern-rock", "jam-rock", 0.74f }, { "southern-rock", "americana", 0.56f },
    { "southern-rock", "country", 0.48f }, { "southern-rock", "hard-rock", 0.48f },
    { "blues-rock", "blues", 0.76f }, { "blues-rock", "hard-rock", 0.56f }, { "blues-rock", "jam-rock", 0.60f },
    { "soft-rock", "yacht-rock", 0.76f }, { "soft-rock", "pop-rock", 0.66f }, { "soft-rock", "sophisti-pop", 0.58f },
    { "yacht-rock", "sophisti-pop", 0.74f }, { "yacht-rock", "jazz-fusion", 0.46f }, { "yacht-rock", "smooth-jazz", 0.48f },
    /* alt / grunge / punk / heavy / industrial */
    { "alt-rock", "grunge", 0.80f }, { "alt-rock", "britpop", 0.68f }, { "alt-rock", "post-punk", 0.58f },
    { "alt-rock", "pop-rock", 0.50f }, { "alt-rock", "pop-punk", 0.58f }, { "alt-rock", "nu-metal", 0.48f },
    { "alt-rock", "industrial", 0.46f }, { "alt-rock", "experimental", 0.42f },
    { "grunge", "hard-rock", 0.58f }, { "grunge", "heavy-metal", 0.46f }, { "grunge", "punk-rock", 0.48f },
    { "post-punk", "new-wave", 0.78f }, { "post-punk", "synth-pop", 0.52f }, { "post-punk", "industrial", 0.46f },
    { "new-wave", "synth-pop", 0.76f }, { "new-wave", "sophisti-pop", 0.60f }, { "new-wave", "art-pop", 0.58f },
    { "new-wave", "pop-rock", 0.50f },
    { "punk-rock", "pop-punk", 0.76f }, { "punk-rock", "garage-rock", 0.62f }, { "punk-rock", "hard-rock", 0.46f },
    { "pop-punk", "pop-rock", 0.48f }, { "britpop", "pop-rock", 0.56f },
    { "heavy-metal", "hard-rock", 0.74f }, { "heavy-metal", "industrial-metal", 0.72f }, { "heavy-metal", "nu-metal", 0.68f },
    { "heavy-metal", "russian-rock", 0.46f },
    { "industrial", "industrial-metal", 0.82f }, { "industrial", "nu-metal", 0.56f }, { "industrial", "electronic", 0.48f },
    { "industrial", "experimental", 0.56f }, { "industrial", "trip-hop", 0.44f }, { "industrial", "score", 0.36f },
    { "industrial-metal", "nu-metal", 0.68f }, { "industrial-metal", "hard-rock", 0.50f },
    { "nu-metal", "hard-rock", 0.52f }, { "nu-metal", "hip-hop", 0.38f },
    /* pop family */
    { "pop", "dance-pop", 0.72f }, { "pop", "pop-rock", 0.68f }, { "pop", "synth-pop", 0.68f },
    { "pop", "sophisti-pop", 0.62f }, { "pop", "art-pop", 0.60f }, { "pop", "rnb", 0.52f },
    { "pop", "russian-pop", 0.72f }, { "pop", "hyperpop", 0.55f }, { "pop", "nu-disco", 0.54f },
    { "synth-pop", "sophisti-pop", 0.66f }, { "synth-pop", "art-pop", 0.62f }, { "synth-pop", "electronic", 0.68f },
    { "synth-pop", "dance-pop", 0.62f }, { "synth-pop", "nu-disco", 0.56f },
    { "sophisti-pop", "art-pop", 0.60f }, { "sophisti-pop", "pop-rock", 0.52f }, { "sophisti-pop", "smooth-jazz", 0.46f },
    { "dance-pop", "hyperpop", 0.70f }, { "dance-pop", "disco", 0.62f }, { "dance-pop", "nu-disco", 0.68f },
    { "dance-pop", "rnb", 0.54f }, { "dance-pop", "electronic", 0.56f }, { "dance-pop", "russian-pop", 0.64f },
    { "disco", "nu-disco", 0.84f }, { "disco", "funk", 0.68f }, { "disco", "soul", 0.50f },
    { "nu-disco", "funk", 0.58f }, { "nu-disco", "electronic", 0.56f },
    { "easy-listening", "lounge", 0.80f }, { "easy-listening", "smooth-jazz", 0.52f }, { "easy-listening", "soft-rock", 0.44f },
    /* electronic */
    { "electronic", "ambient", 0.62f }, { "electronic", "downtempo", 0.72f }, { "electronic", "trance", 0.72f },
    { "electronic", "big-beat", 0.74f }, { "electronic", "trip-hop", 0.66f }, { "electronic", "krautrock", 0.60f },
    { "electronic", "new-age", 0.58f }, { "electronic", "experimental", 0.54f },
    { "ambient", "new-age", 0.76f }, { "ambient", "downtempo", 0.70f }, { "ambient", "score", 0.56f },
    { "downtempo", "trip-hop", 0.80f }, { "downtempo", "new-age", 0.56f }, { "downtempo", "lounge", 0.54f },
    { "trance", "big-beat", 0.58f }, { "trance", "new-age", 0.46f },
    { "big-beat", "hip-hop", 0.44f }, { "big-beat", "industrial", 0.42f },
    { "trip-hop", "hip-hop", 0.44f }, { "trip-hop", "art-pop", 0.44f },
    /* jazz */
    { "jazz", "modal-jazz", 0.78f }, { "jazz", "hard-bop", 0.78f }, { "jazz", "jazz-fusion", 0.72f },
    { "jazz", "cool-jazz", 0.78f }, { "jazz", "smooth-jazz", 0.60f },
    { "modal-jazz", "hard-bop", 0.72f }, { "modal-jazz", "cool-jazz", 0.74f }, { "modal-jazz", "jazz-fusion", 0.56f },
    { "hard-bop", "cool-jazz", 0.64f }, { "jazz-fusion", "funk", 0.62f }, { "jazz-fusion", "experimental", 0.44f },
    { "jazz-fusion", "smooth-jazz", 0.52f }, { "cool-jazz", "lounge", 0.48f }, { "smooth-jazz", "lounge", 0.58f },
    /* groove / roots */
    { "funk", "soul", 0.74f }, { "funk", "philly-soul", 0.68f }, { "funk", "rnb", 0.62f }, { "funk", "hip-hop", 0.46f },
    { "soul", "philly-soul", 0.88f }, { "soul", "rnb", 0.76f }, { "soul", "blues", 0.56f }, { "soul", "lounge", 0.40f },
    { "philly-soul", "disco", 0.60f }, { "rnb", "hip-hop", 0.62f },
    { "reggae", "dub", 0.86f }, { "reggae", "soul", 0.40f }, { "reggae", "funk", 0.36f },
    { "country", "americana", 0.80f }, { "country", "folk", 0.62f }, { "country", "blues", 0.46f },
    { "americana", "folk", 0.74f }, { "americana", "acoustic", 0.54f }, { "americana", "blues-rock", 0.46f },
    { "folk", "acoustic", 0.76f }, { "folk", "soft-rock", 0.42f },
    /* screen / orchestral / regional */
    { "soundtrack", "score", 0.88f }, { "soundtrack", "orchestral", 0.62f }, { "soundtrack", "lounge", 0.46f },
    { "score", "orchestral", 0.72f }, { "score", "classical", 0.54f }, { "score", "ambient", 0.50f },
    { "classical", "orchestral", 0.86f }, { "lounge", "latin", 0.42f },
    { "latin", "pop", 0.44f }, { "latin", "dance-pop", 0.48f }, { "latin", "world", 0.54f },
    { "world", "new-age", 0.52f }, { "world", "folk", 0.42f },
    { "russian-rock", "classic-rock", 0.52f }, { "russian-rock", "hard-rock", 0.56f },
    { "russian-pop", "dance-pop", 0.60f }, { "russian-pop", "synth-pop", 0.46f }
};

static const aff_pair VIBE_AFF[] = {
    /* energy & drive */
    { "driving", "high-energy", 0.62f }, { "driving", "upbeat", 0.48f }, { "driving", "nocturnal", 0.36f },
    { "driving", "groovy", 0.42f }, { "driving", "anthemic", 0.44f },
    { "high-energy", "heavy", 0.58f }, { "high-energy", "raw", 0.52f }, { "high-energy", "danceable", 0.48f },
    { "high-energy", "rebellious", 0.52f },
    { "upbeat", "sunny", 0.68f }, { "upbeat", "euphoric", 0.60f }, { "upbeat", "playful", 0.56f },
    { "upbeat", "danceable", 0.56f }, { "upbeat", "anthemic", 0.50f },
    { "laid-back", "chill", 0.80f }, { "laid-back", "smooth", 0.64f }, { "laid-back", "warm", 0.58f },
    { "laid-back", "sunny", 0.44f }, { "laid-back", "groovy", 0.36f },
    { "chill", "meditative", 0.72f }, { "chill", "atmospheric", 0.54f }, { "chill", "smooth", 0.56f },
    { "chill", "intimate", 0.52f }, { "chill", "nocturnal", 0.42f },
    { "meditative", "atmospheric", 0.66f }, { "meditative", "hypnotic", 0.58f }, { "meditative", "spatial", 0.52f },
    /* mood & darkness */
    { "dark", "moody", 0.72f }, { "dark", "heavy", 0.62f }, { "dark", "nocturnal", 0.56f },
    { "dark", "dramatic", 0.52f }, { "dark", "rebellious", 0.48f }, { "dark", "melancholic", 0.50f },
    { "melancholic", "moody", 0.74f }, { "melancholic", "intimate", 0.58f }, { "melancholic", "nostalgic", 0.54f },
    { "melancholic", "dramatic", 0.40f }, { "melancholic", "acoustic", 0.38f },
    { "moody", "nocturnal", 0.66f }, { "moody", "atmospheric", 0.60f }, { "moody", "intimate", 0.46f },
    { "warm", "soulful", 0.64f }, { "warm", "smooth", 0.60f }, { "warm", "nostalgic", 0.54f },
    { "warm", "sunny", 0.56f }, { "warm", "acoustic", 0.48f }, { "warm", "intimate", 0.48f },
    { "sunny", "playful", 0.52f }, { "sunny", "euphoric", 0.46f },
    { "euphoric", "anthemic", 0.64f }, { "euphoric", "danceable", 0.48f }, { "euphoric", "dramatic", 0.40f },
    { "dramatic", "epic", 0.72f }, { "dramatic", "cinematic", 0.66f }, { "dramatic", "anthemic", 0.48f },
    { "rebellious", "raw", 0.64f }, { "rebellious", "heavy", 0.52f },
    /* atmosphere & space */
    { "atmospheric", "spatial", 0.66f }, { "atmospheric", "cinematic", 0.60f }, { "atmospheric", "nocturnal", 0.58f },
    { "atmospheric", "hypnotic", 0.56f }, { "atmospheric", "psychedelic", 0.54f }, { "atmospheric", "epic", 0.46f },
    { "spatial", "polished", 0.56f }, { "spatial", "cinematic", 0.56f }, { "spatial", "psychedelic", 0.52f },
    { "spatial", "experimental", 0.48f }, { "spatial", "epic", 0.44f },
    { "hypnotic", "psychedelic", 0.64f }, { "hypnotic", "groovy", 0.56f }, { "hypnotic", "nocturnal", 0.48f },
    { "hypnotic", "experimental", 0.48f }, { "hypnotic", "danceable", 0.44f },
    { "psychedelic", "experimental", 0.62f }, { "psychedelic", "epic", 0.44f },
    { "cinematic", "epic", 0.72f }, { "cinematic", "nocturnal", 0.46f },
    /* groove & texture */
    { "groovy", "funky", 0.78f }, { "groovy", "danceable", 0.66f }, { "groovy", "soulful", 0.48f },
    { "funky", "danceable", 0.60f }, { "funky", "playful", 0.52f }, { "funky", "soulful", 0.54f },
    { "heavy", "raw", 0.54f }, { "polished", "smooth", 0.58f }, { "polished", "virtuosic", 0.44f },
    { "intimate", "acoustic", 0.68f }, { "intimate", "soulful", 0.50f },
    { "soulful", "smooth", 0.52f }, { "virtuosic", "experimental", 0.42f }, { "virtuosic", "epic", 0.40f },
    { "nostalgic", "anthemic", 0.40f }
};

/* ---------------------------------------------------------------- car moods */
static const char *const M_NIGHT_V[] = { "nocturnal", "atmospheric", "moody", "smooth" };
static const char *const M_ROAD_V[]  = { "driving", "upbeat", "anthemic", "sunny" };
static const char *const M_SHOW_V[]  = { "spatial", "polished", "cinematic", "atmospheric" };
static const char *const M_GROOVE_V[] = { "groovy", "funky", "danceable", "hypnotic" };
static const char *const M_DARK_V[]  = { "dark", "heavy", "rebellious", "raw" };
static const char *const M_CHILL_V[] = { "chill", "laid-back", "warm", "intimate" };
static const char *const M_SPACE_V[] = { "psychedelic", "spatial", "experimental", "hypnotic" };
static const char *const M_EPIC_V[]  = { "epic", "cinematic", "dramatic", "virtuosic" };

static const sr_mood MOODS[] = {
    { "late-night", "Late Night Drive", "nocturnal, moody, smooth",       M_NIGHT_V, 4, NULL, 0 },
    { "road-trip",  "Road Trip",        "driving, upbeat, anthemic",      M_ROAD_V,  4, NULL, 0 },
    { "showcase",   "5.1 Showcase",     "spatial, polished, cinematic",   M_SHOW_V,  4, NULL, 0 },
    { "groove",     "Deep Groove",      "groovy, funky, danceable",       M_GROOVE_V, 4, NULL, 0 },
    { "heavy-dark", "Heavy & Dark",     "dark, heavy, raw",               M_DARK_V,  4, NULL, 0 },
    { "chill-warm", "Chill & Warm",     "chill, laid-back, warm",         M_CHILL_V, 4, NULL, 0 },
    { "space",      "Space & Trippy",   "psychedelic, spatial, hypnotic", M_SPACE_V, 4, NULL, 0 },
    { "epic",       "Epic & Dramatic",  "epic, cinematic, dramatic",      M_EPIC_V,  4, NULL, 0 }
};
#define N_MOODS ((int)(sizeof MOODS / sizeof *MOODS))

int sr_mood_count(void) { return N_MOODS; }
const sr_mood *sr_mood_get(int idx) { return idx >= 0 && idx < N_MOODS ? &MOODS[idx] : NULL; }
int sr_genre_count(void) { return N_GENRES; }
const char *sr_genre_name(int idx) { return idx >= 0 && idx < N_GENRES ? GENRES[idx] : NULL; }
int sr_vibe_count(void) { return N_VIBES; }
const char *sr_vibe_name(int idx) { return idx >= 0 && idx < N_VIBES ? VIBES[idx] : NULL; }

const char *sr_tag_label(const char *slug, char *buf, int cap)
{
    static const char *const ODD[][2] = { { "rnb", "R&B" }, { "hip-hop", "Hip-Hop" }, { "trip-hop", "Trip-Hop" }, { "post-punk", "Post-Punk" },
        { "synth-pop", "Synth-Pop" }, { "sophisti-pop", "Sophisti-Pop" }, { "nu-disco", "Nu-Disco" }, { "laid-back", "Laid-Back" }, { "high-energy", "High-Energy" }, { "alt-rock", "Alternative Rock" } };
    for (size_t i = 0; i < sizeof ODD / sizeof *ODD; i++) if (!strcmp(slug, ODD[i][0])) { snprintf(buf, (size_t)cap, "%s", ODD[i][1]); return buf; }
    int n = 0, up = 1;
    for (; *slug && n < cap - 1; slug++) {
        char c = *slug == '-' ? ' ' : *slug;
        buf[n++] = up && c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        up = c == ' ';
    }
    if (cap > 0) buf[n] = 0;
    return buf;
}

/* ---------------------------------------------------------------- affinity matrices */
static float G_SIM[N_GENRES * N_GENRES];
static float V_SIM[N_VIBES * N_VIBES];
static int AFF_INIT;

static int find_str(const char *const *tab, int n, const char *s)
{
    for (int i = 0; i < n; i++) if (!strcmp(tab[i], s)) return i;
    return -1;
}

static void init_aff_table(float *m, const char *const *tab, int n, const aff_pair *pairs, size_t npairs)
{
    for (int i = 0; i < n; i++) m[i * n + i] = 1.0f;
    for (size_t k = 0; k < npairs; k++) {
        int a = find_str(tab, n, pairs[k].a);
        int b = find_str(tab, n, pairs[k].b);
        if (a < 0 || b < 0) continue;
        if (pairs[k].w > m[a * n + b]) m[a * n + b] = pairs[k].w;
        if (pairs[k].w > m[b * n + a]) m[b * n + a] = pairs[k].w;
    }
    /* One restrained transitive hop (damped) so close cousins share soft affinity. */
    float *tmp = calloc((size_t)(n * n), sizeof(float));
    if (!tmp) return;
    memcpy(tmp, m, (size_t)(n * n) * sizeof(float));
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            float best = tmp[i * n + j];
            for (int k = 0; k < n; k++) {
                if (k == i || k == j) continue;
                float via = m[i * n + k] * m[k * n + j] * 0.85f;
                if (via > best) best = via;
            }
            if (best > 0.25f) tmp[i * n + j] = tmp[j * n + i] = best;
        }
    }
    memcpy(m, tmp, (size_t)(n * n) * sizeof(float));
    free(tmp);
}

static void ensure_aff(void)
{
    if (AFF_INIT) return;
    init_aff_table(G_SIM, GENRES, N_GENRES, GENRE_AFF, sizeof GENRE_AFF / sizeof *GENRE_AFF);
    init_aff_table(V_SIM, VIBES, N_VIBES, VIBE_AFF, sizeof VIBE_AFF / sizeof *VIBE_AFF);
    AFF_INIT = 1;
}

/* ---------------------------------------------------------------- engine state */
#define TOP_K 16

typedef struct { int idx; float w; } nbr;

typedef struct {
    int id;             /* >= 0 canonical index, or -1 - custom_idx */
    const char *raw;
    float idf;
} tag_ref;

typedef struct {
    tag_ref g[SR_MAX_TAGS]; int ng;
    tag_ref v[SR_MAX_TAGS]; int nv;
    nbr nb[TOP_K]; int nnb;
    float nb_norm;
} item_vec;

typedef struct { char *name; int df; float idf; } custom_tag;

struct sr_suggest {
    const sr_lib *lib;
    const sr_taste *taste;
    int n;
    float g_idf[N_GENRES];
    float v_idf[N_VIBES];
    custom_tag *g_cust; int ng_cust;
    custom_tag *v_cust; int nv_cust;
    item_vec *items;
};

static int intern_custom(custom_tag **arr, int *n, const char *s)
{
    for (int i = 0; i < *n; i++) if (!strcmp((*arr)[i].name, s)) return i;
    custom_tag *m = realloc(*arr, sizeof *m * (size_t)(*n + 1));
    if (!m) return -1;
    *arr = m;
    (*arr)[*n].name = strdup(s);
    (*arr)[*n].df = 0;
    (*arr)[*n].idf = 1.0f;
    return (*n)++;
}

static float tag_aff(int id_a, const char *raw_a, int id_b, const char *raw_b, const float *mat, int n)
{
    if (id_a >= 0 && id_b >= 0) return mat[id_a * n + id_b];
    if (id_a < 0 && id_b < 0 && raw_a && raw_b && !strcmp(raw_a, raw_b)) return 1.0f;
    return 0.0f;
}

static float soft_bma(const tag_ref *A, int na, const tag_ref *B, int nb, const float *mat, int dim)
{
    if (!na || !nb) return -1.0f;
    float num_a = 0, den_a = 0, num_b = 0, den_b = 0;
    for (int i = 0; i < na; i++) {
        float best = 0;
        for (int j = 0; j < nb; j++) {
            float k = tag_aff(A[i].id, A[i].raw, B[j].id, B[j].raw, mat, dim);
            if (k > best) best = k;
        }
        num_a += A[i].idf * best;
        den_a += A[i].idf;
    }
    for (int j = 0; j < nb; j++) {
        float best = 0;
        for (int i = 0; i < na; i++) {
            float k = tag_aff(B[j].id, B[j].raw, A[i].id, A[i].raw, mat, dim);
            if (k > best) best = k;
        }
        num_b += B[j].idf * best;
        den_b += B[j].idf;
    }
    if (den_a <= 0 || den_b <= 0) return 0.0f;
    return 0.5f * (num_a / den_a + num_b / den_b);
}

static float era_sim(int ya, int yb)
{
    if (ya <= 0 || yb <= 0) return -1.0f;
    float d = (float)(ya - yb);
    return expf(-(d * d) / (2.0f * 12.0f * 12.0f));
}

static float direct_sim(const sr_suggest *sg, int a, int b)
{
    const item_vec *xa = &sg->items[a], *xb = &sg->items[b];
    float gs = soft_bma(xa->g, xa->ng, xb->g, xb->ng, G_SIM, N_GENRES);
    float vs = soft_bma(xa->v, xa->nv, xb->v, xb->nv, V_SIM, N_VIBES);
    float es = era_sim(sg->lib->albums[a].year, sg->lib->albums[b].year);
    float sum = 0, wsum = 0;
    if (gs >= 0) { sum += 0.43f * gs; wsum += 0.43f; }
    if (vs >= 0) { sum += 0.45f * vs; wsum += 0.45f; }
    if (es >= 0) { sum += 0.12f * es; wsum += 0.12f; }
    if (gs < 0 && vs < 0) {                     /* a card without tags: the same artist at least */
        const char *by = sg->lib->albums[a].artist;
        if (sg->lib->albums[a].by == sg->lib->albums[b].by && strcasecmp(by, "Unknown artist") && strcasecmp(by, "Various Artists")) return 0.6f;
    }
    if (wsum <= 0) return 0.0f;
    float s = sum / wsum;
    /* Gently prefer richly tagged comparisons over genre-only/untagged fallbacks. */
    if (vs < 0) s *= 0.88f;
    if (gs < 0) s *= 0.85f;
    return s;
}

static float nbr_cosine(const item_vec *a, const item_vec *b)
{
    if (a->nb_norm <= 0 || b->nb_norm <= 0) return 0.0f;
    float dot = 0;
    for (int i = 0; i < a->nnb; i++) {
        for (int j = 0; j < b->nnb; j++) {
            if (a->nb[i].idx == b->nb[j].idx) {
                dot += a->nb[i].w * b->nb[j].w;
                break;
            }
        }
    }
    return dot / (a->nb_norm * b->nb_norm);
}

static void insert_nbr(item_vec *it, int idx, float w)
{
    if (w <= 0.05f) return;
    int pos = it->nnb;
    if (pos == TOP_K) {
        if (w <= it->nb[TOP_K - 1].w) return;
        pos = TOP_K - 1;
    } else {
        it->nnb++;
    }
    while (pos > 0 && w > it->nb[pos - 1].w) {
        it->nb[pos] = it->nb[pos - 1];
        pos--;
    }
    it->nb[pos].idx = idx;
    it->nb[pos].w = w;
}

sr_suggest *sr_suggest_new(const sr_lib *lib)
{
    ensure_aff();
    sr_suggest *sg = calloc(1, sizeof *sg);
    if (!sg) return NULL;
    sg->lib = lib;
    sg->n = lib->nalbums;
    sg->items = calloc((size_t)sg->n + 1, sizeof *sg->items);
    if (!sg->items) { free(sg); return NULL; }

    int g_df[N_GENRES] = { 0 }, v_df[N_VIBES] = { 0 };
    for (int i = 0; i < sg->n; i++) {
        const sr_album *al = &lib->albums[i];
        item_vec *it = &sg->items[i];
        for (int k = 0; k < al->ngenres && it->ng < SR_MAX_TAGS; k++) {
            int id = find_str(GENRES, N_GENRES, al->genres[k]);
            if (id >= 0) {
                g_df[id]++;
                it->g[it->ng++] = (tag_ref){ id, GENRES[id], 1.0f };
            } else {
                int ci = intern_custom(&sg->g_cust, &sg->ng_cust, al->genres[k]);
                if (ci >= 0) {
                    sg->g_cust[ci].df++;
                    it->g[it->ng++] = (tag_ref){ -1 - ci, sg->g_cust[ci].name, 1.0f };
                }
            }
        }
        for (int k = 0; k < al->nvibes && it->nv < SR_MAX_TAGS; k++) {
            int id = find_str(VIBES, N_VIBES, al->vibes[k]);
            if (id >= 0) {
                v_df[id]++;
                it->v[it->nv++] = (tag_ref){ id, VIBES[id], 1.0f };
            } else {
                int ci = intern_custom(&sg->v_cust, &sg->nv_cust, al->vibes[k]);
                if (ci >= 0) {
                    sg->v_cust[ci].df++;
                    it->v[it->nv++] = (tag_ref){ -1 - ci, sg->v_cust[ci].name, 1.0f };
                }
            }
        }
    }

    float nf = (float)(sg->n > 0 ? sg->n : 1);
    for (int i = 0; i < N_GENRES; i++) sg->g_idf[i] = logf(1.0f + (nf + 1.0f) / ((float)g_df[i] + 1.0f));
    for (int i = 0; i < N_VIBES; i++)  sg->v_idf[i] = logf(1.0f + (nf + 1.0f) / ((float)v_df[i] + 1.0f));
    for (int i = 0; i < sg->ng_cust; i++) sg->g_cust[i].idf = logf(1.0f + (nf + 1.0f) / ((float)sg->g_cust[i].df + 1.0f));
    for (int i = 0; i < sg->nv_cust; i++) sg->v_cust[i].idf = logf(1.0f + (nf + 1.0f) / ((float)sg->v_cust[i].df + 1.0f));

    for (int i = 0; i < sg->n; i++) {
        item_vec *it = &sg->items[i];
        for (int k = 0; k < it->ng; k++)
            it->g[k].idf = it->g[k].id >= 0 ? sg->g_idf[it->g[k].id] : sg->g_cust[-1 - it->g[k].id].idf;
        for (int k = 0; k < it->nv; k++)
            it->v[k].idf = it->v[k].id >= 0 ? sg->v_idf[it->v[k].id] : sg->v_cust[-1 - it->v[k].id].idf;
    }

    /* Build sparse top-K direct similarity neighborhoods for two-hop smoothing. */
    for (int i = 0; i < sg->n; i++)
        for (int j = i + 1; j < sg->n; j++) {
            float w = direct_sim(sg, i, j);
            insert_nbr(&sg->items[i], j, w);
            insert_nbr(&sg->items[j], i, w);
        }
    for (int i = 0; i < sg->n; i++) {
        float ns = 0;
        for (int k = 0; k < sg->items[i].nnb; k++) ns += sg->items[i].nb[k].w * sg->items[i].nb[k].w;
        sg->items[i].nb_norm = sqrtf(ns);
    }
    return sg;
}

void sr_suggest_free(sr_suggest *sg)
{
    if (!sg) return;
    for (int i = 0; i < sg->ng_cust; i++) free(sg->g_cust[i].name);
    for (int i = 0; i < sg->nv_cust; i++) free(sg->v_cust[i].name);
    free(sg->g_cust);
    free(sg->v_cust);
    free(sg->items);
    free(sg);
}

float sr_suggest_pair_sim(const sr_suggest *sg, int a, int b)
{
    if (!sg || a < 0 || b < 0 || a >= sg->n || b >= sg->n || a == b) return 0.0f;
    float s0 = direct_sim(sg, a, b);
    float sc = nbr_cosine(&sg->items[a], &sg->items[b]);
    float s = 0.78f * s0 + 0.22f * sc;
    return s > 1.0f ? 1.0f : s < 0.0f ? 0.0f : s;
}

/* ---------------------------------------------------------------- explanation builder */
static void append_tag(char *out, size_t cap, int *used, const char *s, int sep_dot)
{
    int len = (int)strlen(out);
    if (len >= (int)cap - 2) return;
    if (*used) snprintf(out + len, cap - (size_t)len, sep_dot ? " \xc2\xb7 %s" : ", %s", s);
    else snprintf(out + len, cap - (size_t)len, "%s", s);
    *used = 1;
}

static void top_matches(const tag_ref *cand, int nc, const tag_ref *seed, int ns,
                        const float *mat, int dim, const char **pick, int npick, int *got)
{
    float best_sc[4] = { 0 };
    *got = 0;
    for (int i = 0; i < nc; i++) {
        float mk = 0;
        for (int j = 0; j < ns; j++) {
            float k = tag_aff(cand[i].id, cand[i].raw, seed[j].id, seed[j].raw, mat, dim);
            if (k > mk) mk = k;
        }
        if (mk < 0.65f) continue;
        float sc = mk * cand[i].idf;
        int pos = *got;
        if (pos == npick) {
            if (sc <= best_sc[npick - 1]) continue;
            pos = npick - 1;
        } else (*got)++;
        while (pos > 0 && sc > best_sc[pos - 1]) {
            best_sc[pos] = best_sc[pos - 1];
            pick[pos] = pick[pos - 1];
            pos--;
        }
        best_sc[pos] = sc;
        pick[pos] = cand[i].raw;
    }
}

static void explain_tags(char *out, size_t cap, const item_vec *cand, const tag_ref *sg_g, int nsg,
                         const tag_ref *sg_v, int nsv, int year)
{
    const char *gp[2], *vp[2];
    char lb[48];
    int ng = 0, nv = 0, used = 0;
    out[0] = 0;
    if (nsg > 0) top_matches(cand->g, cand->ng, sg_g, nsg, G_SIM, N_GENRES, gp, 1, &ng);
    if (nsv > 0) top_matches(cand->v, cand->nv, sg_v, nsv, V_SIM, N_VIBES, vp, 2, &nv);
    for (int i = 0; i < ng; i++) append_tag(out, cap, &used, sr_tag_label(gp[i], lb, sizeof lb), 0);
    for (int i = 0; i < nv; i++) append_tag(out, cap, &used, sr_tag_label(vp[i], lb, sizeof lb), i == 0 && ng > 0);
    if (!used && cand->ng > 0) append_tag(out, cap, &used, sr_tag_label(cand->g[0].raw, lb, sizeof lb), 0);
    if (!used && cand->nv > 0) append_tag(out, cap, &used, sr_tag_label(cand->v[0].raw, lb, sizeof lb), 0);
    if (!used && year > 0) snprintf(out, cap, "%ds", (year / 10) * 10);
}

/* ---------------------------------------------------------------- what was listened to */
#define FRESH_SONGS 40.0f       /* an album heard so many songs ago counts a third of one heard just now */

void sr_suggest_taste(sr_suggest *sg, const sr_taste *t) { if (sg) sg->taste = t; }

static int never(const sr_suggest *sg, int i) { return sg->taste && sg->taste->never[i]; }

/* 0 .. 1: how lately the album was heard */
static float lately(const sr_suggest *sg, int i)
{
    const sr_taste *t = sg->taste;
    return t && t->heard[i] ? expf(-(float)(t->seq - t->last[i]) / FRESH_SONGS) : 0.0f;
}

static float by_taste(const sr_suggest *sg, int i, float rel, int fresh)
{
    const sr_taste *t = sg->taste;
    if (!t || rel <= 0) return rel;
    rel -= 0.22f * (float)t->passed[i] / (float)(t->heard[i] + t->passed[i] + 2);
    if (fresh) rel -= 0.14f * lately(sg, i);
    return rel > 0.02f ? rel : 0.02f;           /* last, but not gone: only "never" is that */
}

/* ---------------------------------------------------------------- MMR re-ranker */
static int mmr_select(const sr_suggest *sg, const float *rel_in, const uint8_t *skip,
                      int seed_artist, float lambda, float rep1, float rep2, int fresh,
                      const char **reasons, sr_rec *out, int max)
{
    if (!sg || !out || max <= 0 || sg->n <= 0) return 0;
    uint8_t *picked = calloc((size_t)sg->n, 1);
    int *artist_cnt = calloc((size_t)sg->lib->nartists + 1, sizeof(int));
    float *max_sim = calloc((size_t)sg->n, sizeof(float));      /* to what is picked already */
    float *rel = malloc((size_t)sg->n * sizeof(float));
    int nout = 0;
    if (!picked || !artist_cnt || !max_sim || !rel) { free(picked); free(artist_cnt); free(max_sim); free(rel); return 0; }
    for (int i = 0; i < sg->n; i++) {
        rel[i] = by_taste(sg, i, rel_in[i], fresh);
        picked[i] = (skip && skip[i]) || never(sg, i) || rel_in[i] <= 0.01f;
    }

    while (nout < max) {
        int best = -1;
        float best_mmr = -1e9f;
        for (int i = 0; i < sg->n; i++) {
            if (picked[i]) continue;
            int by = sg->lib->albums[i].by;
            int ac = artist_cnt[by];
            float apen = ac == 0 ? 0.0f : ac == 1 ? rep1 : rep2;
            if (seed_artist >= 0 && by == seed_artist && ac == 0 && nout < 2) apen += 0.05f;
            float sc = lambda * rel[i] - (1.0f - lambda) * max_sim[i] - apen;
            if (sc > best_mmr) { best_mmr = sc; best = i; }
        }
        if (best < 0) break;
        picked[best] = 1;
        artist_cnt[sg->lib->albums[best].by]++;
        for (int i = 0; i < sg->n; i++) {
            if (picked[i]) continue;
            float d = direct_sim(sg, i, best);
            if (d > max_sim[i]) max_sim[i] = d;
        }
        out[nout].album = best;
        out[nout].raw = rel[best];
        out[nout].seed = -1;
        int pct = (int)(rel[best] * 100.0f + 0.5f);
        out[nout].score = pct > 100 ? 100 : pct < 0 ? 0 : pct;
        if (reasons && reasons[best]) snprintf(out[nout].reason, sizeof out[nout].reason, "%s", reasons[best]);
        else out[nout].reason[0] = 0;
        nout++;
    }
    free(picked);
    free(artist_cnt);
    free(max_sim);
    free(rel);
    return nout;
}

/* ---------------------------------------------------------------- public APIs */
int sr_suggest_similar(const sr_suggest *sg, int seed, sr_rec *out, int max)
{
    if (!sg || seed < 0 || seed >= sg->n || !out || max <= 0) return 0;
    float *rel = calloc((size_t)sg->n, sizeof(float));
    uint8_t *skip = calloc((size_t)sg->n, 1);
    char (*rbuf)[80] = calloc((size_t)sg->n, sizeof *rbuf);
    const char **rptrs = calloc((size_t)sg->n, sizeof *rptrs);
    if (!rel || !skip || !rbuf || !rptrs) { free(rel); free(skip); free(rbuf); free(rptrs); return 0; }
    skip[seed] = 1;
    const item_vec *sv = &sg->items[seed];
    for (int i = 0; i < sg->n; i++) {
        if (i == seed) continue;
        rel[i] = sr_suggest_pair_sim(sg, seed, i);
        explain_tags(rbuf[i], sizeof rbuf[i], &sg->items[i], sv->g, sv->ng, sv->v, sv->nv, sg->lib->albums[i].year);
        rptrs[i] = rbuf[i];
    }
    int n = mmr_select(sg, rel, skip, sg->lib->albums[seed].by, 0.82f, 0.24f, 0.42f, 0, rptrs, out, max);
    for (int k = 0; k < n; k++) out[k].seed = seed;
    free(rel); free(skip); free(rbuf); free(rptrs);
    return n;
}

int sr_suggest_mix(const sr_suggest *sg, const int *seeds, const float *weights, int nseeds, int fresh, sr_rec *out, int max)
{
    if (!sg || !seeds || nseeds <= 0 || !out || max <= 0) return 0;
    if (nseeds == 1 && !fresh) return sr_suggest_similar(sg, seeds[0], out, max);
    float *rel = calloc((size_t)sg->n, sizeof(float));
    uint8_t *skip = calloc((size_t)sg->n, 1);
    char (*rbuf)[80] = calloc((size_t)sg->n, sizeof *rbuf);
    const char **rptrs = calloc((size_t)sg->n, sizeof *rptrs);
    int *of = malloc((size_t)sg->n * sizeof(int));              /* the seed each album is nearest to */
    if (!rel || !skip || !rbuf || !rptrs || !of) { free(rel); free(skip); free(rbuf); free(rptrs); free(of); return 0; }

    float wsum = 0;
    for (int k = 0; k < nseeds; k++) {
        if (seeds[k] < 0 || seeds[k] >= sg->n) continue;
        skip[seeds[k]] = 1;
        wsum += weights ? (weights[k] > 0 ? weights[k] : 0) : 1.0f;
    }
    if (wsum <= 0) { free(rel); free(skip); free(rbuf); free(rptrs); free(of); return 0; }

    for (int i = 0; i < sg->n; i++) {
        of[i] = -1;
        if (skip[i]) continue;
        float acc = 0, mx = 0;
        int best_seed = -1;
        for (int k = 0; k < nseeds; k++) {
            int s = seeds[k];
            if (s < 0 || s >= sg->n) continue;
            float w = weights ? (weights[k] > 0 ? weights[k] : 0) : 1.0f;
            float sim = sr_suggest_pair_sim(sg, s, i);
            acc += w * sim;
            if (sim > mx) { mx = sim; best_seed = s; }
        }
        /* Max-biased blend avoids averaging two distinct tastes into bland middle ground. */
        rel[i] = 0.65f * (acc / wsum) + 0.35f * mx;
        of[i] = best_seed;
        if (best_seed >= 0) {
            const item_vec *sv = &sg->items[best_seed];
            explain_tags(rbuf[i], sizeof rbuf[i], &sg->items[i], sv->g, sv->ng, sv->v, sv->nv, sg->lib->albums[i].year);
            rptrs[i] = rbuf[i];
        }
    }
    int n = mmr_select(sg, rel, skip, -1, 0.78f, 0.18f, 0.38f, fresh, rptrs, out, max);
    for (int k = 0; k < n; k++) out[k].seed = of[out[k].album];
    free(rel); free(skip); free(rbuf); free(rptrs); free(of);
    return n;
}

#define SEEDS 6
int sr_suggest_for_you(const sr_suggest *sg, int now, sr_rec *out, int max)
{
    int seeds[SEEDS], n = 0;
    float w[SEEDS];
    if (!sg) return 0;
    const sr_taste *t = sg->taste;
    if (now >= 0 && now < sg->n) { seeds[n] = now; w[n++] = 1.0f; }
    int fixed = n;
    for (int i = 0; t && i < sg->n; i++) {
        if (i == now || !t->heard[i] || t->never[i]) continue;
        /* one song may have been an accident, five were none; an album of last month still counts a little */
        float h = (float)t->heard[i], v = (0.15f + 0.85f * lately(sg, i)) * h / (h + 2.0f) * h / (h + (float)t->passed[i]);
        int k = n < SEEDS ? n++ : SEEDS;
        if (k == SEEDS) { if (v <= w[SEEDS - 1]) continue; k--; }
        for (; k > fixed && w[k - 1] < v; k--) { w[k] = w[k - 1]; seeds[k] = seeds[k - 1]; }
        w[k] = v; seeds[k] = i;
    }
    return n ? sr_suggest_mix(sg, seeds, w, n, 1, out, max) : 0;
}

static unsigned mixed(unsigned h) { h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; return h ^ h >> 16; }
static float dice(unsigned seed, int i) { return (float)(mixed(seed + (unsigned)i * 2654435761u) & 0xffff) / 65535.0f; }

int sr_suggest_any(const sr_suggest *sg, unsigned seed, sr_rec *out, int max)
{
    if (!sg) return 0;
    float *rel = calloc((size_t)sg->n + 1, sizeof(float));
    if (!rel) return 0;
    for (int i = 0; i < sg->n; i++) rel[i] = 0.3f + 0.6f * dice(seed, i);
    int n = mmr_select(sg, rel, NULL, -1, 0.95f, 0.18f, 0.38f, 1, NULL, out, max);
    free(rel);
    return n;
}

int sr_suggest_decade(const sr_suggest *sg, int decade, sr_rec *out, int max)
{
    if (!sg) return 0;
    float *rel = calloc((size_t)sg->n + 1, sizeof(float));
    uint8_t *skip = calloc((size_t)sg->n + 1, 1);
    char (*rbuf)[80] = calloc((size_t)sg->n + 1, sizeof *rbuf);
    const char **rptrs = calloc((size_t)sg->n + 1, sizeof *rptrs);
    int n = 0;
    if (rel && skip && rbuf && rptrs) {
        for (int i = 0; i < sg->n; i++) {
            skip[i] = sg->lib->albums[i].year / 10 != decade / 10;
            rel[i] = 0.5f;
            if (skip[i]) continue;
            for (int k = 0; sg->taste && k < sg->n; k++)        /* the best of what is listened to stands for the taste */
                if (sg->taste->heard[k] > 1 && k != i) { float v = 0.5f + 0.5f * sr_suggest_pair_sim(sg, i, k); if (v > rel[i]) rel[i] = v; }
            explain_tags(rbuf[i], sizeof rbuf[i], &sg->items[i], NULL, 0, NULL, 0, 0);
            rptrs[i] = rbuf[i];
        }
        n = mmr_select(sg, rel, skip, -1, 0.80f, 0.18f, 0.38f, 0, rptrs, out, max);
    }
    free(rel); free(skip); free(rbuf); free(rptrs);
    return n;
}

void sr_suggest_facets(const sr_suggest *sg, int album, int *genre, int *vibe)
{
    *genre = *vibe = -1;
    if (!sg || album < 0 || album >= sg->n) return;
    const item_vec *it = &sg->items[album];
    float bg = 0, bv = 0;
    for (int pass = 0; pass < 2; pass++) {
        const tag_ref *t = pass ? it->v : it->g;
        for (int k = 0; k < (pass ? it->nv : it->ng); k++) {
            int others = 0;
            if (t[k].id < 0) continue;
            for (int i = 0; i < sg->n; i++) {
                const tag_ref *o = pass ? sg->items[i].v : sg->items[i].g;
                for (int j = 0; i != album && j < (pass ? sg->items[i].nv : sg->items[i].ng); j++) others += o[j].id == t[k].id;
            }
            if (others < 2) continue;
            float w = t[k].idf * (k ? 1.0f : 1.25f);             /* the first one is the one people name */
            if (w > (pass ? bv : bg)) { *(pass ? &bv : &bg) = w; *(pass ? vibe : genre) = t[k].id; }
        }
    }
}

static void build_query_refs(const sr_suggest *sg, const char *const *tags, int ntags,
                             const char *const *canon, int ncanon, const float *idf,
                             const custom_tag *cust, int ncust,
                             tag_ref *out, int *nout)
{
    *nout = 0;
    for (int i = 0; i < ntags && *nout < SR_MAX_TAGS; i++) {
        if (!tags[i] || !tags[i][0]) continue;
        int id = find_str(canon, ncanon, tags[i]);
        float w = id >= 0 ? idf[id] : 1.5f;
        if (id < 0) {
            for (int c = 0; c < ncust; c++) if (!strcmp(cust[c].name, tags[i])) { w = cust[c].idf; break; }
        }
        out[(*nout)++] = (tag_ref){ id, tags[i], w };
    }
}

int sr_suggest_tags(const sr_suggest *sg, const char *const *genres, int ngenres,
                    const char *const *vibes, int nvibes, sr_rec *out, int max)
{
    if (!sg || !out || max <= 0 || (ngenres <= 0 && nvibes <= 0)) return 0;
    tag_ref qg[SR_MAX_TAGS], qv[SR_MAX_TAGS];
    int nqg = 0, nqv = 0;
    build_query_refs(sg, genres, ngenres, GENRES, N_GENRES, sg->g_idf, sg->g_cust, sg->ng_cust, qg, &nqg);
    build_query_refs(sg, vibes, nvibes, VIBES, N_VIBES, sg->v_idf, sg->v_cust, sg->nv_cust, qv, &nqv);
    if (!nqg && !nqv) return 0;

    float *rel = calloc((size_t)sg->n, sizeof(float));
    char (*rbuf)[80] = calloc((size_t)sg->n, sizeof *rbuf);
    const char **rptrs = calloc((size_t)sg->n, sizeof *rptrs);
    if (!rel || !rbuf || !rptrs) { free(rel); free(rbuf); free(rptrs); return 0; }

    for (int i = 0; i < sg->n; i++) {
        const item_vec *it = &sg->items[i];
        /* Asymmetric query coverage: how well does this album satisfy the requested mood/tags? */
        float gs = -1.0f, vs = -1.0f;
        if (nqg > 0 && it->ng > 0) {
            float num = 0, den = 0;
            for (int q = 0; q < nqg; q++) {
                float best = 0;
                for (int k = 0; k < it->ng; k++) {
                    float a = tag_aff(qg[q].id, qg[q].raw, it->g[k].id, it->g[k].raw, G_SIM, N_GENRES);
                    if (a > best) best = a;
                }
                num += qg[q].idf * best; den += qg[q].idf;
            }
            gs = den > 0 ? 0.70f * (num / den) + 0.30f * soft_bma(qg, nqg, it->g, it->ng, G_SIM, N_GENRES) : 0.0f;
        }
        if (nqv > 0 && it->nv > 0) {
            float num = 0, den = 0;
            for (int q = 0; q < nqv; q++) {
                float best = 0;
                for (int k = 0; k < it->nv; k++) {
                    float a = tag_aff(qv[q].id, qv[q].raw, it->v[k].id, it->v[k].raw, V_SIM, N_VIBES);
                    if (a > best) best = a;
                }
                num += qv[q].idf * best; den += qv[q].idf;
            }
            vs = den > 0 ? 0.70f * (num / den) + 0.30f * soft_bma(qv, nqv, it->v, it->nv, V_SIM, N_VIBES) : 0.0f;
        }
        if (nqg > 0 && nqv > 0) rel[i] = ((gs < 0 ? 0 : gs) + (vs < 0 ? 0 : vs)) * 0.5f;
        else if (nqv > 0) rel[i] = vs < 0 ? 0 : vs;
        else rel[i] = gs < 0 ? 0 : gs;
        explain_tags(rbuf[i], sizeof rbuf[i], it, qg, nqg, qv, nqv, sg->lib->albums[i].year);
        rptrs[i] = rbuf[i];
    }
    /* what is asked for by name has to be it: on a small card the list ends before the albums that hardly fit */
    float best = 0;
    for (int i = 0; i < sg->n; i++) if (!never(sg, i) && rel[i] > best) best = rel[i];
    for (int i = 0; i < sg->n; i++) if (rel[i] < 0.55f * best) rel[i] = 0;
    int n = mmr_select(sg, rel, NULL, -1, 0.82f, 0.16f, 0.34f, 0, rptrs, out, max);
    free(rel); free(rbuf); free(rptrs);
    return n;
}

int sr_suggest_mood(const sr_suggest *sg, int mood_idx, sr_rec *out, int max)
{
    const sr_mood *m = sr_mood_get(mood_idx);
    if (!m) return 0;
    return sr_suggest_tags(sg, m->genres, m->ngenres, m->vibes, m->nvibes, out, max);
}

/* ---------------------------------------------------------------- the songs of a mix */
static int says(const char *title, const char *word)    /* as a word of its own, in any case */
{
    size_t n = strlen(word);
    for (const char *p = title; *p; p++)
        if (!strncasecmp(p, word, n) && !isalpha((unsigned char)p[n]) && (p == title || !isalpha((unsigned char)p[-1]))) return 1;
    return 0;
}

/* how good it is to hear this song alone, out of its album */
static float song_worth(const sr_suggest *sg, int song, unsigned seed)
{
    static const char *const NOT_A_SONG[] = { "intro", "introduction", "outro", "interlude", "skit", "commentary", "interview", "reprise", "announcement",
                                              "applause", "band introductions", "tuning" };
    const sr_song *s = &sg->lib->songs[song];
    const sr_album *a = &sg->lib->albums[s->album];
    float w = 0.8f * dice(seed ^ 0x5bd1e995u, song);
    if (s->secs > 0 && s->secs < 75) w -= 2.0f;
    else if (s->secs > 0 && s->secs < 120) w -= 0.3f;
    else if (s->secs > 720) w -= 0.4f;
    for (size_t i = 0; i < sizeof NOT_A_SONG / sizeof *NOT_A_SONG; i++) if (says(s->title, NOT_A_SONG[i])) { w -= 1.0f; break; }
    if (a->title[0] && a->n > 1 && !strcasecmp(s->title, a->title)) w += 0.3f;
    if (sg->taste && sg->taste->lately[song]) w -= 1.5f;
    return w;
}

#define ARTIST_GAP 4
#define ALBUM_GAP 6
int sr_suggest_songs(const sr_suggest *sg, const sr_rec *recs, int nrecs, int after, int formats,
                     int *out_songs, int max_songs, unsigned seed)
{
    if (!sg || !recs || nrecs <= 0 || !out_songs || max_songs <= 0) return 0;
    int *uses = calloc((size_t)nrecs, sizeof(int)), *by_uses = calloc((size_t)sg->lib->nartists + 1, sizeof(int)), ns = 0;
    float *top = calloc((size_t)nrecs, sizeof(float));
    uint8_t *used = calloc((size_t)sg->lib->nsongs + 1, 1), *none = calloc((size_t)nrecs, 1);
    if (!uses || !by_uses || !top || !used || !none) { free(uses); free(by_uses); free(top); free(used); free(none); return 0; }
    float best_raw = 0.01f;
    for (int i = 0; i < nrecs; i++) if (recs[i].raw > best_raw) best_raw = recs[i].raw;
    for (int i = 0; i < nrecs; i++) { top[i] = recs[i].raw / best_raw; top[i] *= top[i]; }        /* the near ones first, the far ones when these had their turns */

    int prev = after;
    while (ns < max_songs) {
        int bi = -1;
        float bs = -1e9f;
        for (int i = 0; i < nrecs; i++) {
            int al = recs[i].album, by = sg->lib->albums[al].by;
            if (none[i]) continue;
            float s = 0.9f * top[i] - 0.22f * (float)uses[i] - 0.10f * (float)by_uses[by] + 0.12f * dice(seed + (unsigned)ns * 7919u, al);
            if (prev >= 0) s += 0.30f * sr_suggest_pair_sim(sg, prev, al);
            for (int k = 1; k <= ALBUM_GAP && k <= ns; k++) {
                int pa = sg->lib->songs[out_songs[ns - k]].album;
                if (pa == al) { s -= 1.0f; break; }
                if (k <= ARTIST_GAP && sg->lib->albums[pa].by == by) { s -= 0.8f; break; }
            }
            if (!ns && after >= 0 && sg->lib->albums[after].by == by) s -= 0.4f;
            if (s > bs) { bs = s; bi = i; }
        }
        if (bi < 0) break;
        const sr_album *a = &sg->lib->albums[recs[bi].album];
        int pick = -1;
        float pw = -1e9f;
        for (int k = a->first; k < a->first + a->n; k++) {
            if (used[k] || !(formats & (sr_is_dts(sg->lib->songs[k].path) ? 2 : 1))) continue;
            if (sg->lib->songs[k].secs > 0 && sg->lib->songs[k].secs < 30) continue;
            float w = song_worth(sg, k, seed);
            if (w > pw) { pw = w; pick = k; }
        }
        if (pick < 0) { none[bi] = 1; continue; }
        used[pick] = 1;
        uses[bi]++;
        by_uses[a->by]++;
        out_songs[ns++] = pick;
        prev = recs[bi].album;
    }
    free(uses); free(by_uses); free(top); free(used); free(none);
    return ns;
}
