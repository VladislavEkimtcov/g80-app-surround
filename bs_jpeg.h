/* bs_jpeg.h — Self-contained JPEG/PNG decoder, scaler/cropper, LRU image cache, hero WCAG check. */
#ifndef BS_JPEG_H
#define BS_JPEG_H

#include <cairo/cairo.h>
#include <stddef.h>
#include <stdint.h>

typedef struct bs_img_cache bs_img_cache;

/* Decode a JPEG (or PNG) file on disk to RGB24 pixel buffer (0x00RRGGBB). Caller frees *out_pixels.
 * Returns 0 on success, -1 on error. */
int bs_decode_image_file(const char *path, uint32_t **out_pixels, int *out_w, int *out_h);

/* Create/destroy LRU cache holding up to max_items scaled Cairo surfaces. */
bs_img_cache *bs_img_cache_new(int max_items);
void bs_img_cache_free(bs_img_cache *c);
void bs_img_cache_clear(bs_img_cache *c);

/* Return cached Cairo RGB24 surface scaled and cropped to (w, h). Owned by cache; do not destroy. */
cairo_surface_t *bs_img_get_cropped(bs_img_cache *c, const char *path, int w, int h, int focus_top);

/* Return cached Cairo RGB24 surface scaled proportionally to fit (max_w, max_h). Owned by cache. */
cairo_surface_t *bs_img_get_fit_width(bs_img_cache *c, const char *path, int max_w, int max_h,
                                      int *out_w, int *out_h);

/* Sample bottom scrim region of cropped hero image and return 1 if WCAG contrast blocks are needed. */
int bs_img_needs_hero_blocks(bs_img_cache *c, const char *path, int w, int h);

#endif
