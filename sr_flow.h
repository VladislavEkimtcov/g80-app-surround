/* sr_flow.h: Cover Flow from ready-made pictures. Turning a cover costs a division and a far memory jump per pixel, too
 * much for the unit 13 times a frame; so every cover is turned beforehand, on the computer that makes the album
 * (tools/flowgen.c -> <album>/flow.bin), in the few angles that an animation at 15 frames a second shows. The car copies
 * rows. An album without the file (put on the card by hand) is turned once in the app, with the same code. */
#ifndef SR_FLOW_H
#define SR_FLOW_H
#include <stddef.h>
#include <stdint.h>

#define FL_W 1280
#define FL_H 480                /* the band's height */
#define FL_S 360                /* the cover in front */
#define FL_SIDE 140             /* the width of a turned cover */
#define FL_STEP 104             /* from one turned cover to the next */
#define FL_Y 14                 /* the first row of a picture in the band */
#define FL_ROWS 452             /* rows of a picture: the cover, 2 dark ones, 90 of its reflection */
#define FL_Q 4                  /* angles per place: positions are multiples of 1/4 */
#define FL_PARTS (2 * FL_Q + 1) /* fully turned left, right; then less turned ...; the last one is the front */
#define FL_FILE "flow.bin"
#define FL_HEAD 16              /* "SRFLOW01", size of cover.jpg, 0 (both 32 bits, little-endian) */

int    fl_part(int q);                          /* q = places from the front in quarters (-4 or less .. 4 or more) -> the part */
int    fl_width(int part);
size_t fl_offset(int part);                     /* in the file, after FL_HEAD; pictures are FL_ROWS x width, 16-bit 565 */
size_t fl_bytes(int part);
int    fl_x(int q);                             /* the left edge in the band */
void   fl_head(uint8_t *out, uint32_t cover_size);
/* Turn an n x n cover (0xRRGGBB; NULL = none). ss x ss samples a pixel. */
void   fl_render(const uint32_t *im, int n, int part, int ss, uint16_t *out);
/* Copy a picture into the band (32 bits a pixel, stride in pixels); its slanted upper edge is blended. */
void   fl_blit(uint32_t *band, int stride, const uint16_t *pic, int part, int x);
#endif
