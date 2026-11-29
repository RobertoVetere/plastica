/*
 * Shared definitions of the Plastica processes on QNX OS 8.0.
 *
 * Process map (priorities are SCHED_FIFO unless stated):
 *   plastica-plantd     root  70  1 kHz joint control loop of the robot (the thing that must never be late)
 *                             65  vibration "DMA": one 0.34 s window per period into shared memory, pulse to inferd
 *   plastica-inferd     root  50  features + active model (+ shadow model) on every window; atomic model switch
 *   plastica-guardiand  root  40  owns the model store and the device memory; validates, shadows, promotes, rolls back
 *   plastica-learnd     qnxuser, SCHED_SPORADIC 12 -> 5 when its CPU budget is spent; abilities denied and locked
 *   plastica-ctl        root  20  resource manager /dev/plastica (cat / echo) + TCP telemetry for the dashboard
 *   plastica-superd     root  60  starts everything, restarts what dies, kills a learner that overruns its deadline
 * Data flows only through: shared memory (read-only for everyone except its single writer per field), pulses and
 * MsgSend/MsgReceive (priority inheritance: a server works at its client's priority).
 */
#ifndef PLASTICA_SYS_H
#define PLASTICA_SYS_H

#include <stdatomic.h>
#include <stdint.h>
#include <sys/iomsg.h>

#include "../core/plastica.h"

#define PS_SHM_NAME "/plastica"
#define PS_LEARN_NAME "plastica-learn"
#define PS_GUARD_NAME "plastica-guard"
#define PS_PLANT_NAME "plastica-plant"
#define PS_INFER_NAME "plastica-infer"
#define PS_TCP_PORT 7777

#define PS_NSLOTS 4          /* model slots in shared memory */
#define PS_NWIN 4            /* vibration windows in flight (ring) */
#define PS_NREC 512          /* inference records kept for the dashboard */
#define PS_NEV 128           /* event log */
#define PS_NRECENT 256       /* recent windows' features, so the operator can label what the machine just did */
#define PS_HIST 64           /* latency histogram buckets (us, log2 spaced) */

/* --------------------------------------------------------------- timing statistics (one writer each) */

typedef struct {
    _Atomic uint64_t count;
    _Atomic uint64_t misses;        /* ran later than its deadline */
    _Atomic uint32_t last_us, max_us, p99_us;
    _Atomic uint32_t max_late_us;   /* wake-up lateness */
    _Atomic uint32_t last_late_us;
    _Atomic uint32_t hist[PS_HIST]; /* lateness, bucket = floor(log2(us+1)*4) */
} ps_timing;

/* --------------------------------------------------------------- records */

typedef struct {
    uint64_t seq;          /* window number */
    uint64_t t_ns;         /* CLOCK_MONOTONIC at the end of inference */
    uint64_t gen_active, gen_shadow;
    float rpm;
    uint8_t truth;         /* scenario ground truth: for the dashboard ONLY, never given to the learner */
    uint8_t pred, pred_shadow; /* pred_shadow = 255 if no shadow */
    uint8_t joint;
    float prob[PL_NC], prob_shadow[PL_NC];
    uint32_t infer_us;
    uint32_t window_id;    /* index in the recording pack */
} ps_record;

typedef struct {
    uint64_t t_ns;
    uint32_t kind;         /* PS_EV_* */
    uint32_t code;
    char text[176];
} ps_event;

enum {
    PS_EV_INFO = 0, PS_EV_LESSON, PS_EV_LEARN, PS_EV_VERDICT, PS_EV_SHADOW, PS_EV_PROMOTE, PS_EV_ROLLBACK,
    PS_EV_ATTACK, PS_EV_RESTART, PS_EV_BUDGET
};

typedef struct {
    float f[PL_NF];
    uint32_t window_id;
    uint8_t truth;
    uint8_t pred;
    uint16_t pad;
    uint64_t seq;
} ps_recent;

/* --------------------------------------------------------------- the shared memory object */

typedef struct {
    uint32_t magic, version;
    uint64_t boot_ns;

    /* model store: written ONLY by guardiand; inferd reads the slot index atomically once per window */
    pl_model slot[PS_NSLOTS];
    _Atomic int32_t active_slot;      /* never -1 after boot */
    _Atomic int32_t shadow_slot;      /* -1: no shadow */
    _Atomic int32_t previous_slot;    /* for rollback, -1 if none */
    _Atomic uint64_t inferd_gen_seen; /* generation inferd last used: guardiand never rewrites a slot in use */

    /* vibration ring: written by plantd, read by inferd */
    struct {
        _Atomic uint64_t seq;
        uint32_t window_id, n;
        float fs, rpm;
        uint8_t truth, joint, pad[2];
        float x[PL_NMAX];
    } win[PS_NWIN];
    _Atomic uint64_t win_head;

    /* results: written by inferd */
    ps_record rec[PS_NREC];
    _Atomic uint64_t rec_head;
    ps_recent recent[PS_NRECENT];
    _Atomic uint64_t recent_head;
    int live_conf_active[PL_NC][PL_NC];  /* live confusion vs scenario truth, since last model change */
    int live_conf_shadow[PL_NC][PL_NC];

    /* events: any process appends through ps_event_log() (atomic ticket) */
    ps_event ev[PS_NEV];
    _Atomic uint64_t ev_head;

    /* timing: control loop (plantd), sensor (plantd), inference (inferd) */
    ps_timing t_ctl, t_sensor, t_infer;
    _Atomic uint32_t ctl_period_us, win_period_us;
    float joint_pos[6], joint_ref[6];   /* the robot arm, for the dashboard */
    _Atomic int32_t scenario;           /* plantd: what the machine is doing */
    _Atomic uint32_t joint_rpm;         /* spindle speed of the monitored joint */

    /* learner progress: written by guardiand from learnd's replies */
    struct {
        _Atomic int32_t state;          /* PS_LS_* */
        _Atomic int32_t step, steps, attempt, folds_done, folds;
        _Atomic uint32_t cpu_us;        /* CPU time the learner used for this lesson */
        _Atomic uint32_t wall_ms;
        _Atomic uint32_t budget_hits;   /* times SCHED_SPORADIC dropped it to its low priority */
        float loss;
        pl_guard_report report;
        float cv_recall[PL_NC];
        _Atomic int32_t shadow_left, shadow_total;
        _Atomic int32_t lesson_n;
        _Atomic uint32_t lesson_id;     /* +1 when a lesson ends (promoted or rejected) */
    } learn;

    _Atomic uint32_t restarts[8];        /* superd: per process */
    _Atomic int32_t hog;                 /* noisy neighbour on/off */
} ps_shm;

enum { PS_LS_IDLE = 0, PS_LS_LEARNING, PS_LS_CHECKING, PS_LS_SHADOW, PS_LS_REJECTED, PS_LS_PROMOTED };

#define PS_MAGIC 0x50534831u

/* --------------------------------------------------------------- messages */

enum {
    PS_MSG_LEARN = _IO_MAX + 0x100, /* guardiand -> learnd: lesson + memory + cfg; reply: candidate */
    PS_MSG_PROGRESS,                /* learnd -> guardiand pulse payload (value = step) */
    PS_MSG_CMD,                     /* ctl -> guardiand / plantd: text command */
};

typedef struct {
    uint16_t type, subtype;
    pl_model parent;
    pl_learn_cfg cfg;
    int32_t nteach, nreplay;
    int32_t misbehave;              /* attack: 1 = run away (never finish), 2 = corrupt the candidate */
    int32_t reply_pid, reply_chid;  /* where progress pulses go */
    pl_case cases[PL_MAX_TEACH + PL_MAX_REPLAY];
} ps_msg_learn;

typedef struct {
    int32_t status;                 /* 0 ok */
    int32_t steps;
    uint32_t cpu_us;
    float loss;
    pl_model cand;
} ps_reply_learn;

typedef struct {
    uint16_t type, subtype;
    char text[240];
} ps_msg_cmd;

typedef struct {
    int32_t status;
    char text[240];
} ps_reply_cmd;

/* --------------------------------------------------------------- helpers (ps_common.c) */

ps_shm *ps_attach(int create, int writable);
uint64_t ps_now_ns(void);
void ps_event_log(ps_shm *s, uint32_t kind, uint32_t code, const char *fmt, ...);
void ps_timing_add(ps_timing *t, uint32_t late_us, uint32_t exec_us, int missed);
int ps_set_fifo(int prio);
uint32_t ps_cycles_to_us(uint64_t cycles);

#endif
