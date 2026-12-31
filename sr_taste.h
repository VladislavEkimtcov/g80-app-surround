/* sr_taste.h: what was listened to, as the service noted it (sr_keep.Taste) and tells it: for each album the songs heard, the suggested songs passed
 * over, when it was heard last (counted in songs: the unit's clock jumps by years) and "never suggest it"; and the last songs themselves. */
#ifndef SR_TASTE_H
#define SR_TASTE_H
#include <stdint.h>
#include "sr_lib.h"

typedef struct {
    int seq;                                    /* so many songs were heard in all; 0: nothing is known */
    int *heard, *passed, *last;                 /* by album */
    unsigned char *never;
    unsigned char *lately;                      /* by song: one of the last 240 */
    uint32_t *crc;                              /* by song: its folder and file */
} sr_taste;

int  sr_taste_init(sr_taste *t, const sr_lib *lib);     /* 0: no memory */
void sr_taste_free(sr_taste *t);
void sr_taste_album(sr_taste *t, const sr_lib *lib, const char *line);         /* "HEARD\tPASSED\tLAST\tNEVER\tFOLDER" */
void sr_taste_songs(sr_taste *t, const sr_lib *lib, int seq, const char *line); /* "CRC CRC ..." */
#endif
