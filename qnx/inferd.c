/*
 * plastica-inferd: condition monitoring of the joint bearing, on every window.
 *
 * Woken by plantd's pulse, it extracts the physics features and runs the ACTIVE model, plus the SHADOW model
 * when the guardian is trialling a candidate (the shadow is computed and recorded, never acted upon).
 * The model is chosen by reading one atomic slot index at the start of each window: a promotion or a rollback
 * takes effect exactly between two windows, never in the middle of one. Inferd never writes a model.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "plastica_sys.h"

static ps_shm *S;
static pl_scratch scratch; /* static: no allocation on the real-time path */
static pl_orders ORD;

static void run_window(uint64_t seq) {
    int slot = (int)(seq % PS_NWIN);
    if (atomic_load(&S->win[slot].seq) != seq) return; /* overwritten: we were too slow (counted below) */
    uint64_t t0 = ps_now_ns(), c0 = ClockCycles();
    uint32_t n = S->win[slot].n;
    float fs = S->win[slot].fs, rpm = S->win[slot].rpm;
    uint8_t truth = S->win[slot].truth;
    uint32_t wid = S->win[slot].window_id;
    float f[PL_NF];
    if (pl_features(S->win[slot].x, (int)n, fs, rpm / 60.0f, &ORD, &scratch, f) != 0) return;
    if (atomic_load(&S->win[slot].seq) != seq) { /* torn: the ring wrapped while we read */
        ps_timing_add(&S->t_infer, 0, 0, 1);
        return;
    }

    int a = atomic_load(&S->active_slot), sh = atomic_load(&S->shadow_slot);
    const pl_model *ma = &S->slot[a];
    static uint64_t last_gen = ~0ull;
    if (ma->generation != last_gen) {
        memset(S->live_conf_active, 0, sizeof S->live_conf_active);
        last_gen = ma->generation;
    }
    atomic_store(&S->inferd_gen_seen, ma->generation);

    uint64_t r = atomic_load(&S->rec_head);
    ps_record *rec = &S->rec[r % PS_NREC];
    memset(rec, 0, sizeof *rec);
    rec->seq = seq;
    rec->rpm = rpm;
    rec->truth = truth;
    rec->window_id = wid;
    rec->joint = S->win[slot].joint;
    rec->gen_active = ma->generation;
    rec->pred = (uint8_t)pl_infer(ma, f, rec->prob);
    S->live_conf_active[truth][rec->pred]++;
    rec->pred_shadow = 255;
    if (sh >= 0 && sh < PS_NSLOTS && sh != a) {
        const pl_model *ms = &S->slot[sh];
        static uint64_t last_sgen = ~0ull;
        if (ms->generation != last_sgen) {
            memset(S->live_conf_shadow, 0, sizeof S->live_conf_shadow);
            last_sgen = ms->generation;
        }
        rec->gen_shadow = ms->generation;
        rec->pred_shadow = (uint8_t)pl_infer(ms, f, rec->prob_shadow);
        S->live_conf_shadow[truth][rec->pred_shadow]++;
    }
    uint32_t exec = ps_cycles_to_us(ClockCycles() - c0);
    rec->infer_us = exec;
    rec->t_ns = ps_now_ns();
    atomic_store(&S->rec_head, r + 1);

    uint64_t h = atomic_load(&S->recent_head);
    ps_recent *rc = &S->recent[h % PS_NRECENT];
    memcpy(rc->f, f, sizeof f);
    rc->window_id = wid;
    rc->truth = truth;
    rc->pred = rec->pred;
    rc->seq = seq;
    atomic_store(&S->recent_head, h + 1);

    uint32_t period = atomic_load(&S->win_period_us);
    uint32_t late = (uint32_t)((t0 > 0 ? 0 : 0));
    ps_timing_add(&S->t_infer, late, exec, period && exec > period);
}

int main(void) {
    S = ps_attach(0, 1);
    if (!S) { perror("inferd: shm"); return 1; }
    ORD = pl_fault_orders(&pl_skf6205);
    ps_set_fifo(50);
    name_attach_t *att = name_attach(NULL, PS_INFER_NAME, 0);
    if (!att) { perror("inferd: name_attach"); return 1; }
    ps_event_log(S, PS_EV_INFO, 0, "inferd: monitoring with model generation %llu",
                 (unsigned long long)S->slot[atomic_load(&S->active_slot)].generation);
    uint64_t done = 0;
    for (;;) {
        struct _pulse p;
        int rcvid = MsgReceive(att->chid, &p, sizeof p, NULL);
        if (rcvid == -1) continue;
        if (rcvid > 0) { /* connect or unexpected message */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (p.code < _PULSE_CODE_MINAVAIL) continue;
        uint64_t head = atomic_load(&S->win_head);
        /* catch up: process the newest window; older ones that were overwritten count as misses */
        if (done && head > done + 1) {
            for (uint64_t k = done + 1; k < head && k + PS_NWIN <= head; k++) ps_timing_add(&S->t_infer, 0, 0, 1);
        }
        run_window(head);
        done = head;
    }
}
