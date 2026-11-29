/*
 * plastica-plantd: the machine.
 *
 *  - Control thread, SCHED_FIFO 70, 1 kHz: the joint servo loop of a 6-axis arm doing pick-and-place. It is the
 *    hard real-time work that learning must never disturb; every tick measures its own wake-up lateness and
 *    execution time with ClockCycles() and counts deadline misses.
 *  - Sensor thread, SCHED_FIFO 65: every 341 ms puts the next 0.34 s vibration window of the monitored joint's
 *    bearing into a shared-memory ring (as a DMA engine would) and sends a pulse to inferd. The windows are real
 *    accelerometer recordings (CWRU), chosen by the current scenario. The scenario's ground truth travels with
 *    the window for the dashboard only.
 *  - Command server (name "plastica-plant"): "scenario auto|normal|inner_race|ball|outer_race".
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "plastica_sys.h"
#include "pack.h"

#define PULSE_TICK (_PULSE_CODE_MINAVAIL + 1)

static ps_shm *S;
static pk_pack P;

/* ------------------------------------------------------------------ 1 kHz joint control loop */

static void *control(void *arg) {
    (void)arg;
    ps_set_fifo(70);
    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, 70, PULSE_TICK, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    const uint32_t period_us = 1000;
    atomic_store(&S->ctl_period_us, period_us);
    struct itimerspec it = {{0, period_us * 1000}, {0, period_us * 1000}};
    timer_settime(tid, 0, &it, NULL);

    double q[6] = {0}, dq[6] = {0};
    uint64_t start = ps_now_ns(), k = 0;
    struct _pulse pulse;
    for (;;) {
        if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) == -1) continue;
        uint64_t now = ps_now_ns(), c0 = ClockCycles();
        k++;
        uint64_t expected = start + k * period_us * 1000ull;
        uint32_t late = now > expected ? (uint32_t)((now - expected) / 1000) : 0;
        if (late > 50 * period_us) { /* resynchronise after a long pause (e.g. VM suspended) */
            start = now - k * period_us * 1000ull;
            late = 0;
        }
        /* pick-and-place: smooth periodic references, PD + simple joint dynamics */
        double t = (double)(now - S->boot_ns) * 1e-9;
        for (int j = 0; j < 6; j++) {
            double ref = 0.6 * sin(2 * M_PI * 0.25 * t + j * 0.9) * (j == 0 ? 1.4 : 1.0) +
                         0.25 * sin(2 * M_PI * 0.5 * t + j);
            double u = 400.0 * (ref - q[j]) - 40.0 * dq[j];
            dq[j] += u * 0.001;
            q[j] += dq[j] * 0.001;
            S->joint_ref[j] = (float)ref;
            S->joint_pos[j] = (float)q[j];
        }
        uint32_t exec = ps_cycles_to_us(ClockCycles() - c0);
        ps_timing_add(&S->t_ctl, late, exec, late + exec > period_us);
    }
    return NULL;
}

/* ------------------------------------------------------------------ scenario */

typedef struct { int cls, len; } seg;
static const seg AUTO[] = {{PL_NORMAL, 6}, {PL_IR, 6}, {PL_NORMAL, 4}, {PL_BALL, 8},
                           {PL_NORMAL, 4}, {PL_OR, 6},  {PL_BALL, 8}};
#define NAUTO ((int)(sizeof AUTO / sizeof AUTO[0]))

static uint32_t lcg = 2463534242u;
static uint32_t rnd(void) { lcg = lcg * 1664525u + 1013904223u; return lcg >> 8; }

static int pick_window(int cls) {
    int cnt = 0;
    for (uint32_t i = 0; i < P.count; i++) cnt += P.win[i].role == PK_LIVE && P.win[i].cls == cls;
    if (!cnt) return -1;
    int k = (int)(rnd() % (uint32_t)cnt);
    for (uint32_t i = 0; i < P.count; i++)
        if (P.win[i].role == PK_LIVE && P.win[i].cls == cls && k-- == 0) return (int)i;
    return -1;
}

static void *sensor(void *arg) {
    (void)arg;
    ps_set_fifo(65);
    int infer = -1;
    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, 65, PULSE_TICK, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    const uint32_t period_us = 341333; /* 16384 samples at 48 kHz */
    atomic_store(&S->win_period_us, period_us);
    struct itimerspec it = {{0, period_us * 1000}, {0, period_us * 1000}};
    timer_settime(tid, 0, &it, NULL);
    uint64_t start = ps_now_ns(), k = 0;
    int si = 0, left = AUTO[0].len;
    struct _pulse pulse;
    for (;;) {
        if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) == -1) continue;
        uint64_t now = ps_now_ns(), c0 = ClockCycles();
        k++;
        uint64_t expected = start + k * (uint64_t)period_us * 1000ull;
        uint32_t late = now > expected ? (uint32_t)((now - expected) / 1000) : 0;
        if (late > 10 * period_us) { start = now - k * (uint64_t)period_us * 1000ull; late = 0; }

        int sc = atomic_load(&S->scenario), cls;
        if (sc < 0) { /* auto */
            if (--left < 0) { si = (si + 1) % NAUTO; left = AUTO[si].len - 1; }
            cls = AUTO[si].cls;
        } else {
            cls = sc;
        }
        int w = pick_window(cls);
        if (w < 0) continue;
        uint64_t seq = atomic_load(&S->win_head) + 1;
        int slot = (int)(seq % PS_NWIN);
        const pk_win *src = &P.win[w];
        atomic_store(&S->win[slot].seq, 0); /* invalidate while writing */
        memcpy(S->win[slot].x, pk_samples(&P, (uint32_t)w), sizeof(float) * src->n);
        S->win[slot].n = src->n;
        S->win[slot].fs = (float)src->fs;
        S->win[slot].rpm = (float)src->rpm;
        S->win[slot].truth = src->cls;
        S->win[slot].window_id = (uint32_t)w;
        S->win[slot].joint = 2;
        atomic_store(&S->win[slot].seq, seq);
        atomic_store(&S->win_head, seq);
        atomic_store(&S->joint_rpm, src->rpm);
        if (infer < 0) infer = name_open(PS_INFER_NAME, 0);
        if (infer >= 0 && MsgSendPulse(infer, -1, PULSE_TICK, (int)seq) == -1) {
            name_close(infer);
            infer = -1;
        }
        uint32_t exec = ps_cycles_to_us(ClockCycles() - c0);
        ps_timing_add(&S->t_sensor, late, exec, late + exec > period_us);
    }
    return NULL;
}

/* ------------------------------------------------------------------ commands */

static int parse_class(const char *s) {
    for (int c = 0; c < PL_NC; c++)
        if (strcmp(s, pl_class_name[c]) == 0) return c;
    return -2;
}

int main(int argc, char **argv) {
    const char *pack = argc > 1 ? argv[1] : "/data/plastica/stream.pack";
    S = ps_attach(0, 1);
    if (!S) { perror("plantd: shm"); return 1; }
    if (pk_open(&P, pack) != 0) { fprintf(stderr, "plantd: cannot open %s\n", pack); return 1; }
    atomic_store(&S->scenario, -1);
    ps_event_log(S, PS_EV_INFO, 0, "plantd: %u recorded windows loaded, 1 kHz control loop and sensor up", P.count);

    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_t tc, ts;
    pthread_create(&tc, &a, control, NULL);
    pthread_create(&ts, &a, sensor, NULL);

    ps_set_fifo(30);
    name_attach_t *att = name_attach(NULL, PS_PLANT_NAME, 0);
    if (!att) { perror("plantd: name_attach"); return 1; }
    for (;;) {
        ps_msg_cmd m;
        int rcvid = MsgReceive(att->chid, &m, sizeof m, NULL);
        if (rcvid <= 0) continue;
        if (m.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (m.type != PS_MSG_CMD) { MsgError(rcvid, ENOSYS); continue; }
        m.text[sizeof m.text - 1] = 0;
        ps_reply_cmd r = {0, ""};
        char what[32] = "";
        if (sscanf(m.text, "scenario %31s", what) == 1) {
            int c = strcmp(what, "auto") == 0 ? -1 : parse_class(what);
            if (c == -2) { r.status = -1; snprintf(r.text, sizeof r.text, "unknown scenario %s", what); }
            else {
                atomic_store(&S->scenario, c);
                snprintf(r.text, sizeof r.text, "scenario %s", what);
                ps_event_log(S, PS_EV_INFO, 0, "machine scenario: %s", what);
            }
        } else {
            r.status = -1;
            snprintf(r.text, sizeof r.text, "unknown command");
        }
        MsgReply(rcvid, EOK, &r, sizeof r);
    }
}
