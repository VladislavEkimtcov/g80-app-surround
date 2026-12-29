/* sr_link.h: the wire to the player service (surroundd.py), and a stand-in player for the headless tests. */
#ifndef SR_LINK_H
#define SR_LINK_H
#include <stdint.h>

typedef struct {
    char state[12];             /* stop, wait, play, pause, check */
    int i, shuffle, repeat, qver, n;
    double pos, dur;
    char route[12], note[20];
    int seek, held;             /* the number of the last seek it has done ("seek\tSECS\tENTRY\tNUMBER"); silent, for the car speaks */
} sr_status;

typedef struct sr_link sr_link;
/* What the player says about its list. gen: which list it is about (sr_send "clear\tGEN" names a new one).
 * SR_LIST: the list starts: n entries, the first i of them the album's, the others queued by the driver (s: NULL)
 * SR_SONG: entry i is the song s (a path)
 * SR_NEW:  the same, for a song the driver queued since
 * SR_UP:   the driver's queue, in its order: s = "I I ..." */
enum { SR_LIST, SR_SONG, SR_NEW, SR_UP };
typedef void (*sr_item_fn)(void *ud, int kind, int gen, int i, int n, const char *s);

sr_link *sr_link_new(const char *path, int fake);
void sr_link_free(sr_link *l);
void sr_send(sr_link *l, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Reads what has come. now: ms. Returns 1 when st changed. Reconnects by itself. */
int  sr_poll(sr_link *l, uint64_t now, sr_status *st, sr_item_fn item, void *ud);
/* Sends what is waiting, as far as it goes: before the app is stopped or ends. */
void sr_flush(sr_link *l);
int  sr_up(const sr_link *l);
#endif
