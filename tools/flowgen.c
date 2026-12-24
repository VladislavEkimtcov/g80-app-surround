/* flowgen.c: turn covers for Cover Flow, on the computer (sr_flow.h).   flowgen ALBUM_DIR...   (build.sh flowgen)
 * Reads <album>/cover.jpg, writes <album>/flow.bin (1.9 MB). One that is up to date is left alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bs_jpeg.h"
#include "sr_flow.h"

int main(int c, char **v)
{
    int bad = 0;
    size_t size = fl_offset(FL_PARTS);
    uint8_t *b = malloc(size), old[FL_HEAD];
    if (!b) return 1;
    for (int i = 1; i < c; i++) {
        char in[2000], out[2000], tmp[2010];
        struct stat s, o;
        snprintf(in, sizeof in, "%s/cover.jpg", v[i]);
        snprintf(out, sizeof out, "%s/" FL_FILE, v[i]);
        snprintf(tmp, sizeof tmp, "%s.new", out);
        if (stat(in, &s)) { fprintf(stderr, "no cover: %s\n", v[i]); continue; }
        fl_head(b, (uint32_t)s.st_size);
        FILE *f = fopen(out, "rb");
        int same = f && fread(old, 1, FL_HEAD, f) == FL_HEAD && !memcmp(old, b, FL_HEAD) && !stat(out, &o) && (size_t)o.st_size == size;
        if (f) fclose(f);
        if (same) continue;
        uint32_t *im = NULL;
        int w = 0, h = 0;
        if (bs_decode_image_file(in, &im, &w, &h) || w != h) { fprintf(stderr, "cannot read %s\n", in); bad = 1; free(im); continue; }
        for (int p = 0; p < FL_PARTS; p++) fl_render(im, w, p, 4, (uint16_t *)(void *)(b + fl_offset(p)));
        free(im);
        f = fopen(tmp, "wb");
        if (!f || fwrite(b, 1, size, f) != size || fclose(f) || rename(tmp, out)) { fprintf(stderr, "cannot write %s\n", out); return 1; }
        printf("%s\n", v[i]);
    }
    free(b);
    return bad;
}
