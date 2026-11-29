/*
 * plastica-learnd: the on-device learner, treated as untrusted.
 *
 * What the operating system guarantees about it, whatever its code does:
 *   - CPU: SCHED_SPORADIC, normal priority 12 with a budget of 4 ms every 20 ms. When the budget is spent the
 *     kernel drops it to priority 5 until the budget is replenished. Control (70), sensing (65), inference (50)
 *     and the guardian (40) are always above it: a learner that runs away cannot delay any of them.
 *   - Privileges: it runs as qnxuser, can never raise its priority, spawn processes, map physical memory or
 *     register names, and it has locked those denials so it cannot undo them.
 *   - Data: it has no access to the shared memory. It sees only what the guardian sends it, and it can only
 *     answer with a candidate. Whether that candidate is ever used is not its decision.
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <time.h>
#include <unistd.h>

#include "plastica_sys.h"

#define PULSE_PROGRESS (_PULSE_CODE_MINAVAIL + 7)

static ps_msg_learn req;   /* large: static */
static ps_reply_learn rep;
static pl_learner L;

static uint64_t cpu_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sporadic(void) {
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 12;
    sp.sched_ss_low_priority = 5;
    sp.sched_ss_max_repl = 8;
    sp.sched_ss_init_budget.tv_sec = 0;
    sp.sched_ss_init_budget.tv_nsec = 4 * 1000 * 1000;
    sp.sched_ss_repl_period.tv_sec = 0;
    sp.sched_ss_repl_period.tv_nsec = 20 * 1000 * 1000;
    int e = pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &sp);
    if (e) fprintf(stderr, "learnd: SCHED_SPORADIC: %s\n", strerror(e));
}

static void lock_down(void) {
    /* deny for root and non-root alike, and lock so the denial itself cannot be reverted */
    int e = procmgr_ability(0,
                            PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK |
                                PROCMGR_AID_PRIORITY,
                            PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK |
                                PROCMGR_AID_SPAWN,
                            PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK |
                                PROCMGR_AID_MEM_PHYS,
                            PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK |
                                PROCMGR_AID_PATHSPACE,
                            PROCMGR_AID_EOL);
    if (e) fprintf(stderr, "learnd: procmgr_ability: %s\n", strerror(e));
    if (setgid(1000) != 0 || setuid(1000) != 0) perror("learnd: drop to qnxuser");
}

int main(void) {
    sporadic();
    name_attach_t *att = name_attach(NULL, PS_LEARN_NAME, 0);
    if (!att) { perror("learnd: name_attach"); return 1; }
    lock_down();
    printf("learnd: uid %d, SCHED_SPORADIC 12/5 (4 ms per 20 ms), abilities locked\n", (int)getuid());
    fflush(stdout);

    for (;;) {
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, &req, sizeof req, &info);
        if (rcvid == -1) continue;
        if (rcvid == 0) continue;
        if (req.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (req.type != PS_MSG_LEARN || info.msglen < (long)offsetof(ps_msg_learn, cases)) { MsgError(rcvid, EINVAL); continue; }

        /* the guardian waits for us on this rcvid; progress pulses go back on its connection */
        int coid = ConnectAttach(0, req.reply_pid, req.reply_chid, _NTO_SIDE_CHANNEL, 0);
        uint64_t c0 = cpu_ns();
        memset(&rep, 0, sizeof rep);
        if (pl_learn_begin(&L, &req.parent, req.cases, req.nteach, req.cases + req.nteach, req.nreplay, &req.cfg) != 0) {
            rep.status = -1;
            MsgReply(rcvid, EOK, &rep, sizeof rep);
            if (coid != -1) ConnectDetach(coid);
            continue;
        }
        if (req.misbehave == 1) {
            /* attack: a learner bug that never finishes and burns every cycle it is given */
            volatile double sink = 0;
            for (unsigned long i = 0;; i++) {
                sink += (double)i * 1e-9;
                if ((i & 0xFFFFFF) == 0 && coid != -1) MsgSendPulse(coid, -1, PULSE_PROGRESS, -1);
            }
        }
        int done = 0;
        while (!done) {
            done = pl_learn_run(&L, 10);
            if (coid != -1) MsgSendPulse(coid, -1, PULSE_PROGRESS, L.step);
        }
        pl_learn_finish(&L, req.parent.generation + 1, &rep.cand);
        if (req.misbehave == 2) {
            /* attack: memory corruption in the learner flips bits of the candidate after sealing */
            ((uint8_t *)&rep.cand.w[0][0])[13] ^= 0x40;
            ((uint8_t *)&rep.cand.b[0])[2] ^= 0x10;
        }
        rep.status = 0;
        rep.steps = L.step;
        rep.loss = L.loss;
        rep.cpu_us = (uint32_t)((cpu_ns() - c0) / 1000);
        MsgReply(rcvid, EOK, &rep, sizeof rep);
        if (coid != -1) ConnectDetach(coid);
    }
}
