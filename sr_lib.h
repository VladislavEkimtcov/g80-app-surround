/* sr_lib.h: the music on the card. <medium>/Surround/<folder>/ = one album: album.json (names, years, times, genres,
 * vibes), cover.jpg, thumb.jpg and the songs (*.ac3, *.dts). Without album.json the file names are used. An optional
 * <medium>/Surround/tags.json can supply genres, vibes, and missing year/genre for albums without them in album.json. */
#ifndef SR_LIB_H
#define SR_LIB_H

#define SR_MAX_TAGS 12

typedef struct { char *title, *path; double secs; int album, no; } sr_song;
typedef struct {
    char *dir, *folder, *title, *artist, *genre;
    char **genres; int ngenres;        /* canonical lowercase hyphenated genre tags */
    char **vibes; int nvibes;          /* canonical lowercase hyphenated vibe tags */
    int year, first, n, by;
    long long added;                   /* when its folder was put on the card */
} sr_album; /* by: index into artists */
typedef struct { char *name; int n; } sr_artist;

typedef struct {
    sr_album *albums; int nalbums;     /* by artist, then year */
    sr_song *songs; int nsongs;        /* in album order */
    sr_artist *artists; int nartists;
    int *by_title;                     /* albums by title */
    int *by_new; int nnew;             /* the new albums, newest first: SR_NEW_MAX at most, none SR_NEW_DAYS older than the newest */
    int *song_az;                      /* songs by title */
} sr_lib;

#define SR_NEW_MAX 20
#define SR_NEW_DAYS 60

typedef struct { int kind, idx, score; } sr_hit;
enum { SR_HIT_ARTIST = 0, SR_HIT_ALBUM = 1, SR_HIT_SONG = 2 };

/* roots: folders that hold albums (missing ones are skipped); the same folder twice counts once. */
void sr_lib_load(sr_lib *l, const char *const *roots, int nroots);
void sr_lib_free(sr_lib *l);
int  sr_lib_find(const sr_lib *l, const char *path, int hint);   /* song index or -1 */
int  sr_lib_find_album_folder(const sr_lib *l, const char *folder); /* album index or -1 */
int  sr_lib_search(const sr_lib *l, const char *query, sr_hit *out, int max);
int  sr_is_dts(const char *path);
#endif
