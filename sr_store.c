/* sr_store.c: bin/surround-store, the program that moves albums into the car's Jukebox (its internal disk) and out of it,
 * with the SDK's g80_jukebox (g80-platform specs/20 section 10). The service (sr_store.py) runs one at a time.
 *
 *   surround-store clean                          what a power cut has left behind
 *   surround-store store DIR NAME ADDED [TAGS]    the album folder DIR becomes <store>/NAME. ADDED: when it came to the card, for "New"; it
 *                                                 becomes the folder's time, for on this disk the folder's own says when it was copied.
 *                                                 TAGS: the text of a tags.json with this album in it, for the card's own stays behind
 *   surround-store drop NAME
 *
 * stdout: "p DONE TOTAL" (bytes) while it copies, "r CODE" at the end: 0 or a G80_JB_* code.
 * stdin: "s": slowly, music is read from the same card; "f": no need to; its end: give up, nothing stays. So a service that died takes it along. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#include "g80_jukebox.h"

#define ID "surround"
#define SLOW_MS 100             /* after each 256 KB: 2.5 MB/s at most, an album of 300 MB in two minutes. The factory's copy waits 200 */
#define FAST_MS 4

typedef struct { int slow; long long told; const char *tags; long long added; } job;

static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }

/* Waits so long, and hears what the service says. 0: go on, 1: give up */
static int listen_ms(job *j, long long ms)
{
    long long end = now_ms() + ms;
    for (;;) {
        long long left = end - now_ms();
        if (left < 0) left = 0;
        struct timeval tv = { left / 1000, (int)(left % 1000) * 1000 };
        fd_set r;
        FD_ZERO(&r); FD_SET(0, &r);
        int n = select(1, &r, NULL, NULL, &tv);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n < 0;
        char b[64];
        ssize_t k = read(0, b, sizeof b);
        if (k <= 0) return 1;
        for (ssize_t i = 0; i < k; i++) { if (b[i] == 's') j->slow = 1; if (b[i] == 'f') j->slow = 0; }
    }
}

static int progress(uint64_t done, uint64_t total, const char *rel, void *ud)
{
    job *j = ud;
    long long t = now_ms();
    (void)rel;
    if (t - j->told >= 250) {
        j->told = t;
        printf("p %llu %llu\n", (unsigned long long)done, (unsigned long long)total);
        if (fflush(stdout)) return 1;
    }
    return listen_ms(j, j->slow ? SLOW_MS : FAST_MS);
}

static int prepare(int dfd, void *ud)
{
    job *j = ud;
    if (j->tags && j->tags[0]) {
        size_t n = strlen(j->tags);
        if (unlinkat(dfd, "tags.json", 0) && errno != ENOENT) return G80_JB_EIO;
        int fd = openat(dfd, "tags.json", O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0) return G80_JB_EIO;
        int ok = write(fd, j->tags, n) == (ssize_t)n && !fsync(fd);
        if (close(fd) || !ok) return G80_JB_EIO;
    }
    if (j->added > 0) {
        struct timespec ts[2] = { { (time_t)j->added, 0 }, { (time_t)j->added, 0 } };
        if (futimens(dfd, ts)) return G80_JB_EIO;
    }
    return G80_JB_OK;
}

int main(int argc, char **argv)
{
    int rc = G80_JB_EINVAL;
    if (nice(19) == -1) { /* as it is, then */ }
#if defined(__linux__) && defined(SYS_ioprio_set)
    syscall(SYS_ioprio_set, 1, 0, 3 << 13);     /* this process, the idle class: the disk and the card when nobody else wants them */
#endif
    if (argc == 2 && !strcmp(argv[1], "clean")) {
        rc = g80_jukebox_cleanup(ID);
        if (rc > 0) rc = G80_JB_OK;
    } else if (argc >= 5 && argc <= 6 && !strcmp(argv[1], "store")) {
        job j = { .slow = 1, .told = -1000, .added = atoll(argv[4]), .tags = argc > 5 ? argv[5] : NULL };
        g80_jb_copy_opts o = { .flags = G80_JB_OPT_PRESERVE_MTIME, .progress = progress, .ud = &j, .prepare = prepare };
        rc = g80_jukebox_copy_dir(ID, argv[2], argv[3], &o);
    } else if (argc == 3 && !strcmp(argv[1], "drop")) rc = g80_jukebox_remove(ID, argv[2]);
    printf("r %d\n", rc);
    fflush(stdout);
    return rc != G80_JB_OK;
}
