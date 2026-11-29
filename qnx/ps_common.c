/* Shared-memory attach, clocks, event log and timing statistics. */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

#include "plastica_sys.h"

ps_shm *ps_attach(int create, int writable) {
    int fd = shm_open(PS_SHM_NAME, (create ? O_CREAT : 0) | (writable ? O_RDWR : O_RDONLY), 0644);
    if (fd < 0) return NULL;
    if (create && ftruncate(fd, (off_t)sizeof(ps_shm)) != 0) { close(fd); return NULL; }
    void *p = mmap(NULL, sizeof(ps_shm), PROT_READ | (writable ? PROT_WRITE : 0), MAP_SHARED, fd, 0);
    close(fd);
    return p == MAP_FAILED ? NULL : (ps_shm *)p;
}

uint64_t ps_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void ps_event_log(ps_shm *s, uint32_t kind, uint32_t code, const char *fmt, ...) {
    uint64_t i = atomic_fetch_add(&s->ev_head, 1);
    ps_event *e = &s->ev[i % PS_NEV];
    e->t_ns = ps_now_ns();
    e->kind = kind;
    e->code = code;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof e->text, fmt, ap);
    va_end(ap);
    printf("[plastica] %s\n", e->text);
    fflush(stdout);
}

void ps_timing_add(ps_timing *t, uint32_t late_us, uint32_t exec_us, int missed) {
    atomic_fetch_add(&t->count, 1);
    if (missed) atomic_fetch_add(&t->misses, 1);
    atomic_store(&t->last_us, exec_us);
    atomic_store(&t->last_late_us, late_us);
    if (exec_us > atomic_load(&t->max_us)) atomic_store(&t->max_us, exec_us);
    if (late_us > atomic_load(&t->max_late_us)) atomic_store(&t->max_late_us, late_us);
    int b = (int)(log2((double)late_us + 1.0) * 4.0);
    if (b >= PS_HIST) b = PS_HIST - 1;
    atomic_fetch_add(&t->hist[b], 1);
    /* running p99 of lateness from the histogram */
    uint64_t n = atomic_load(&t->count), acc = 0;
    if (n % 64 == 0) {
        for (int k = 0; k < PS_HIST; k++) {
            acc += atomic_load(&t->hist[k]);
            if (acc * 100 >= n * 99) { atomic_store(&t->p99_us, (uint32_t)(exp2((k + 1) / 4.0) - 1.0)); break; }
        }
    }
}

int ps_set_fifo(int prio) {
    struct sched_param sp = {.sched_priority = prio};
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

uint32_t ps_cycles_to_us(uint64_t cycles) {
    return (uint32_t)(cycles * 1000000ull / SYSPAGE_ENTRY(qtime)->cycles_per_sec);
}
