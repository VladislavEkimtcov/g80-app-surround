/* sr_link.h: the wire to the player service (surroundd.py), and a stand-in player for the headless tests. */
#ifndef SR_LINK_H
#define SR_LINK_H
#include <stdint.h>

typedef struct {
    char state[12];             /* stop, wait, play, pause, check */
    int i, shuffle, repeat, qver, n;
    double pos, dur;
    char route[12], note[20];
} sr_status;

typedef struct sr_link sr_link;
typedef void (*sr_item_fn)(void *ud, int i, int n, const char *path);   /* one queue entry; i == -1: the list starts (n entries) */

sr_link *sr_link_new(const char *path, int fake);
void sr_link_free(sr_link *l);
void sr_send(sr_link *l, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Reads what has come. now: ms. Returns 1 when st changed. Reconnects by itself. */
int  sr_poll(sr_link *l, uint64_t now, sr_status *st, sr_item_fn item, void *ud);
int  sr_up(const sr_link *l);
#endif
