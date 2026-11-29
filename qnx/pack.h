/*
 * Recording pack: real vibration windows (CWRU) prepared on the host by tools/make_assets.py.
 *   header  : "PLPK", version, count
 *   index   : count x pk_win
 *   samples : float32, each window at pk_win.offset (in floats from the start of the sample area)
 */
#ifndef PLASTICA_PACK_H
#define PLASTICA_PACK_H

#include <fcntl.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define PK_MAGIC 0x4B504C50u /* "PLPK" */
enum { PK_LIVE = 0, PK_LESSON = 1 };

typedef struct {
    uint8_t cls, role, size_mils, pad;
    uint16_t rpm, pad2;
    uint32_t fs, n, offset;
} pk_win;

typedef struct {
    uint32_t magic, version, count, pad;
} pk_header;

typedef struct {
    const pk_header *h;
    const pk_win *win;
    const float *samples;
    uint32_t count;
} pk_pack;

static inline int pk_open(pk_pack *p, const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0) { close(fd); return -1; }
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return -1;
    p->h = (const pk_header *)m;
    if (p->h->magic != PK_MAGIC) return -1;
    p->count = p->h->count;
    p->win = (const pk_win *)(p->h + 1);
    p->samples = (const float *)(p->win + p->count);
    return 0;
}

static inline const float *pk_samples(const pk_pack *p, uint32_t i) { return p->samples + p->win[i].offset; }

#endif
