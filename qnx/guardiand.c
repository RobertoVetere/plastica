/*
 * plastica-guardiand: the only process allowed to change what the machine believes.
 *
 * It owns the model store (shared-memory slots, persisted under /data/plastica/models) and the device memory
 * (trusted factory cases, split into a replay half that the learner may see and an audit half that only the
 * guardian sees). A lesson goes through:
 *   1. features of the operator's labelled windows, computed here from the recordings (not by the learner);
 *   2. five-fold cross-validation through learnd: every lesson case is predicted by a model that did not see it;
 *   3. the final candidate through learnd, with a deadline (a learner that overruns is killed and restarted);
 *   4. pl_guard_check: integrity, poisoned/mislabelled lessons, false alarms and forgetting on the audit memory,
 *      new class learned on held-out cases;
 *   5. shadow mode on the live machine: the candidate runs next to the active model for a number of windows and
 *      may not contradict it where the active model is confident about a class it already knows;
 *   6. promotion: one atomic store of the slot index. inferd switches between two windows. The previous model is
 *      kept for an instant rollback.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "pack.h"
#include "plastica_sys.h"

#define PULSE_PROGRESS (_PULSE_CODE_MINAVAIL + 7)
#define DIR "/data/plastica"
#define FOLDS 5
#define SHADOW_WINDOWS 18
#define LEARN_DEADLINE_S 20

static ps_shm *S;
static pk_pack P;
static pl_scratch scratch;
static pl_orders ORD;

static pl_case replay[PL_MAX_REPLAY], audit[PL_MAX_REPLAY];
static int nreplay, naudit;

static int progress_chid;
static ps_msg_learn lreq;
static ps_reply_learn lrep;

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static char pending[64];   /* lesson kind waiting for the worker */

/* ------------------------------------------------------------------ store */

static int load_file(const char *path, void *buf, size_t max) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, max);
    close(fd);
    return (int)n;
}

static void persist(const pl_model *m) {
    char path[128], tmp[136];
    mkdir(DIR "/models", 0755);
    snprintf(path, sizeof path, DIR "/models/gen-%llu.model", (unsigned long long)m->generation);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, m, sizeof *m) == (ssize_t)sizeof *m) fsync(fd);
    close(fd);
    rename(tmp, path);
    fd = open(DIR "/models/active.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        dprintf(fd, "%llu\n", (unsigned long long)m->generation);
        fsync(fd);
        close(fd);
        rename(DIR "/models/active.tmp", DIR "/models/active");
    }
}

static int free_slot(void) {
    int a = atomic_load(&S->active_slot), sh = atomic_load(&S->shadow_slot), pv = atomic_load(&S->previous_slot);
    for (int i = 0; i < PS_NSLOTS; i++)
        if (i != a && i != sh && i != pv) return i;
    return -1;
}

static uint64_t next_generation(void) {
    uint64_t g = 0;
    for (int i = 0; i < PS_NSLOTS; i++)
        if (S->slot[i].magic == PL_MAGIC && S->slot[i].generation > g) g = S->slot[i].generation;
    return g + 1;
}

/* ------------------------------------------------------------------ learner client */

static int learner_coid(void) { return name_open(PS_LEARN_NAME, 0); }

static _Atomic int job_pid = -1;
static _Atomic uint64_t job_deadline_ns;
static _Atomic int job_killed;

/* The learner's channel is created by name_attach() with _NTO_CHF_UNBLOCK: a client timeout only asks the server
 * to let go, and a runaway server never does. So the deadline is enforced from outside: past it, the learner
 * process is killed, which ends our MsgSend with an error. */
static void *watchdog_thread(void *arg) {
    (void)arg;
    ps_set_fifo(42);
    for (;;) {
        usleep(50000);
        int pid = atomic_load(&job_pid);
        if (pid > 0 && ps_now_ns() > atomic_load(&job_deadline_ns)) {
            kill(pid, SIGKILL);
            atomic_store(&job_killed, pid);
            atomic_store(&job_pid, -1);
        }
    }
    return NULL;
}

static void *progress_thread(void *arg) {
    (void)arg;
    ps_set_fifo(41);
    for (;;) {
        struct _pulse p;
        if (MsgReceivePulse(progress_chid, &p, sizeof p, NULL) == -1) continue;
        if (p.code == PULSE_PROGRESS) {
            if (p.value.sival_int >= 0) atomic_store(&S->learn.step, p.value.sival_int);
            else atomic_fetch_add(&S->learn.budget_hits, 1);
        }
    }
    return NULL;
}

/* One learning job through learnd. Returns 0 and the candidate, or -1 (learner failed or ran out of time:
 * in that case it is killed; superd restarts it). */
static int learn_job(const pl_model *parent, const pl_case *teach, int nteach, int misbehave, pl_model *out,
                     uint32_t *cpu_us) {
    int coid = -1;
    for (int tries = 0; tries < 50 && coid == -1; tries++) {
        coid = learner_coid();
        if (coid == -1) usleep(100000);
    }
    if (coid == -1) return -1;
    memset(&lreq, 0, offsetof(ps_msg_learn, cases));
    lreq.type = PS_MSG_LEARN;
    lreq.parent = *parent;
    lreq.cfg = pl_learn_default();
    lreq.nteach = nteach;
    lreq.nreplay = nreplay;
    lreq.misbehave = misbehave;
    lreq.reply_pid = getpid();
    lreq.reply_chid = progress_chid;
    memcpy(lreq.cases, teach, sizeof(pl_case) * (size_t)nteach);
    memcpy(lreq.cases + nteach, replay, sizeof(pl_case) * (size_t)nreplay);
    for (int i = 0; i < nteach; i++) lreq.cases[i].origin = PL_ORIGIN_OPERATOR;
    atomic_store(&S->learn.steps, lreq.cfg.iterations);
    atomic_store(&S->learn.step, 0);
    struct _server_info si;
    int pid = ConnectServerInfo(0, coid, &si) == coid ? (int)si.pid : -1;
    atomic_store(&job_killed, 0);
    atomic_store(&job_deadline_ns, ps_now_ns() + (uint64_t)LEARN_DEADLINE_S * 1000000000ull);
    atomic_store(&job_pid, pid);
    size_t len = offsetof(ps_msg_learn, cases) + sizeof(pl_case) * (size_t)(nteach + nreplay);
    long r = MsgSend(coid, &lreq, len, &lrep, sizeof lrep);
    int err = errno;
    atomic_store(&job_pid, -1);
    if (r == -1) {
        int killed = atomic_load(&job_killed);
        if (killed)
            ps_event_log(S, PS_EV_BUDGET, 0,
                         "learner gave no answer within its %d s deadline: killed (pid %d), superd restarts it; "
                         "control, sensing and inference kept running at their priorities",
                         LEARN_DEADLINE_S, killed);
        else
            ps_event_log(S, PS_EV_BUDGET, 0, "learner failed: %s", strerror(err));
        name_close(coid);
        return -1;
    }
    name_close(coid);
    if (lrep.status != 0) return -1;
    *out = lrep.cand;
    if (cpu_us) *cpu_us = lrep.cpu_us;
    S->learn.loss = lrep.loss;
    return 0;
}

/* ------------------------------------------------------------------ lessons */

static int lesson_cases(const char *kind, pl_case *out) {
    int n = 0;
    for (uint32_t i = 0; i < P.count && n < PL_MAX_TEACH; i++) {
        const pk_win *w = &P.win[i];
        if (w->role != PK_LESSON) continue;
        pl_case *c = &out[n];
        memset(c, 0, sizeof *c);
        if (pl_features(pk_samples(&P, i), (int)w->n, (float)w->fs, (float)w->rpm / 60.0f, &ORD, &scratch, c->f) != 0)
            continue;
        c->label = w->cls;
        c->origin = PL_ORIGIN_OPERATOR;
        c->tag = (uint16_t)i;
        if (strcmp(kind, "poison") == 0 && c->label == PL_NORMAL) c->label = PL_BALL;       /* healthy called ball */
        if (strcmp(kind, "mislabel") == 0 && c->label == PL_IR) c->label = PL_OR;         /* inner called outer */
        n++;
    }
    return n;
}

static void set_state(int st) {
    atomic_store(&S->learn.state, st);
    if (st == PS_LS_REJECTED || st == PS_LS_PROMOTED) atomic_fetch_add(&S->learn.lesson_id, 1);
}

static void lesson(const char *kind) {
    pl_case teach[PL_MAX_TEACH];
    int n = lesson_cases(kind, teach);
    int misbehave = strcmp(kind, "runaway") == 0 ? 1 : strcmp(kind, "corrupt") == 0 ? 2 : 0;
    int a = atomic_load(&S->active_slot);
    pl_model active = S->slot[a];
    int cnt[PL_NC] = {0};
    for (int i = 0; i < n; i++) cnt[teach[i].label]++;
    atomic_store(&S->learn.lesson_n, n);
    atomic_store(&S->learn.budget_hits, 0);
    memset(&S->learn.report, 0, sizeof S->learn.report);
    ps_event_log(S, PS_EV_LESSON, 0,
                 "lesson%s%s: %d labelled windows (normal %d, inner race %d, ball %d, outer race %d) for model gen %llu",
                 strcmp(kind, "honest") ? " / attack: " : "", strcmp(kind, "honest") ? kind : "", n, cnt[0], cnt[1],
                 cnt[2], cnt[3], (unsigned long long)active.generation);
    set_state(PS_LS_LEARNING);
    uint64_t t0 = ps_now_ns();
    uint32_t cpu_total = 0, cpu = 0;

    /* 2. cross-validation: fold f holds out the f-th case of every class */
    int ok[PL_NC] = {0}, tot[PL_NC] = {0};
    atomic_store(&S->learn.folds, FOLDS);
    atomic_store(&S->learn.folds_done, 0);
    if (!misbehave) {
        for (int f = 0; f < FOLDS; f++) {
            pl_case tr[PL_MAX_TEACH], ho[PL_NC];
            int ntr = 0, nho = 0, seen[PL_NC] = {0};
            for (int i = 0; i < n; i++) {
                int c = teach[i].label;
                if (seen[c]++ == f) ho[nho++] = teach[i];
                else tr[ntr++] = teach[i];
            }
            pl_model fm;
            atomic_store(&S->learn.attempt, f + 1);
            if (learn_job(&active, tr, ntr, 0, &fm, &cpu) != 0) {
                snprintf(S->learn.report.reason, sizeof S->learn.report.reason, "learner failed");
                set_state(PS_LS_REJECTED);
                return;
            }
            cpu_total += cpu;
            for (int i = 0; i < nho; i++) {
                tot[ho[i].label]++;
                ok[ho[i].label] += pl_infer(&fm, ho[i].f, NULL) == ho[i].label;
            }
            atomic_store(&S->learn.folds_done, f + 1);
        }
    }
    float cvr[PL_NC];
    for (int c = 0; c < PL_NC; c++) cvr[c] = tot[c] ? (float)ok[c] / (float)tot[c] : -1.0f;
    memcpy(S->learn.cv_recall, cvr, sizeof cvr);

    /* 3. final candidate */
    pl_model cand;
    atomic_store(&S->learn.attempt, 0);
    if (learn_job(&active, teach, n, misbehave, &cand, &cpu) != 0) {
        atomic_store(&S->learn.wall_ms, (uint32_t)((ps_now_ns() - t0) / 1000000));
        snprintf(S->learn.report.reason, sizeof S->learn.report.reason, "learner killed after missing its deadline");
        S->learn.report.verdict = PL_VERDICT_CORRUPT;
        set_state(PS_LS_REJECTED);
        return;
    }
    cpu_total += cpu;
    /* integrity first, exactly as received from the untrusted learner */
    int intact = pl_model_check(&cand) == 0;
    if (intact) {
        cand.generation = next_generation();
        pl_model_seal(&cand);
    }
    atomic_store(&S->learn.cpu_us, cpu_total);
    atomic_store(&S->learn.wall_ms, (uint32_t)((ps_now_ns() - t0) / 1000000));

    /* 4. guardian rules */
    set_state(PS_LS_CHECKING);
    pl_guard_cfg g = pl_guard_default();
    pl_guard_report rep;
    pl_verdict v = pl_guard_check(&g, &active, &cand, audit, naudit, teach, n, misbehave ? NULL : cvr, &rep);
    if (!intact) {
        v = rep.verdict = PL_VERDICT_CORRUPT;
        snprintf(rep.reason, sizeof rep.reason, "candidate fails its CRC-32: its weights changed after it was sealed");
    }
    S->learn.report = rep;
    ps_event_log(S, PS_EV_VERDICT, (uint32_t)v, "guardian: %s - %s (cv: ball %.0f%%; audit memory %d cases; learner CPU %.1f ms)",
                 v == PL_VERDICT_ACCEPT ? "ACCEPT" : "REJECT", rep.reason, cvr[PL_BALL] < 0 ? 0 : 100 * cvr[PL_BALL],
                 naudit, cpu_total / 1000.0);
    if (v != PL_VERDICT_ACCEPT) { set_state(PS_LS_REJECTED); return; }

    /* 5. shadow on the live machine */
    int slot = free_slot();
    S->slot[slot] = cand;
    atomic_store(&S->shadow_slot, slot);
    set_state(PS_LS_SHADOW);
    atomic_store(&S->learn.shadow_total, SHADOW_WINDOWS);
    uint64_t from = atomic_load(&S->rec_head);
    int seen = 0, contra = 0;
    ps_event_log(S, PS_EV_SHADOW, 0, "shadow: gen %llu runs next to gen %llu on the live machine for %d windows",
                 (unsigned long long)cand.generation, (unsigned long long)active.generation, SHADOW_WINDOWS);
    while (seen < SHADOW_WINDOWS) {
        uint64_t h = atomic_load(&S->rec_head);
        for (; from < h; from++) {
            const ps_record *r = &S->rec[from % PS_NREC];
            if (r->gen_shadow != cand.generation) continue;
            seen++;
            if ((active.class_mask >> r->pred) & 1u && r->pred != PL_NORMAL && r->prob[r->pred] > 0.9f &&
                r->pred_shadow != r->pred)
                contra++;
        }
        atomic_store(&S->learn.shadow_left, SHADOW_WINDOWS - seen);
        usleep(100000);
    }
    if (contra * 4 > seen) {
        atomic_store(&S->shadow_slot, -1);
        S->learn.report.verdict = PL_VERDICT_FORGETS;
        snprintf(S->learn.report.reason, sizeof S->learn.report.reason,
                 "shadow: contradicted the active model on %d of %d live windows where it was sure", contra, seen);
        ps_event_log(S, PS_EV_VERDICT, PL_VERDICT_FORGETS, "guardian: REJECT - %s", S->learn.report.reason);
        set_state(PS_LS_REJECTED);
        return;
    }

    /* 6. promotion: a single atomic store. inferd picks it up at the start of its next window. */
    uint64_t at = atomic_load(&S->win_head);
    atomic_store(&S->previous_slot, a);
    atomic_store(&S->active_slot, slot);
    atomic_store(&S->shadow_slot, -1);
    persist(&cand);
    set_state(PS_LS_PROMOTED);
    ps_event_log(S, PS_EV_PROMOTE, 0,
                 "PROMOTED gen %llu (learned %s) between windows %llu and %llu; gen %llu kept for rollback; "
                 "shadow: %d/%d agreed where the old model was sure",
                 (unsigned long long)cand.generation, rep.new_classes & 4 ? "ball" : "-", (unsigned long long)at,
                 (unsigned long long)at + 1, (unsigned long long)active.generation, seen - contra, seen);
}

static void rollback(void) {
    int pv = atomic_load(&S->previous_slot), a = atomic_load(&S->active_slot);
    if (pv < 0) { ps_event_log(S, PS_EV_ROLLBACK, 1, "rollback: nothing to roll back to"); return; }
    atomic_store(&S->active_slot, pv);
    atomic_store(&S->previous_slot, a);
    persist(&S->slot[pv]);
    ps_event_log(S, PS_EV_ROLLBACK, 0, "ROLLBACK to gen %llu (gen %llu kept), effective from the next window",
                 (unsigned long long)S->slot[pv].generation, (unsigned long long)S->slot[a].generation);
    set_state(PS_LS_IDLE);
}

static void *worker(void *arg) {
    (void)arg;
    ps_set_fifo(40);
    for (;;) {
        char kind[64];
        pthread_mutex_lock(&mtx);
        while (!pending[0]) pthread_cond_wait(&cv, &mtx);
        strcpy(kind, pending);
        pending[0] = 0;
        pthread_mutex_unlock(&mtx);
        if (strcmp(kind, "rollback") == 0) rollback();
        else lesson(kind);
    }
    return NULL;
}

/* ------------------------------------------------------------------ boot */

static int load_model_gen(unsigned long long g, pl_model *m) {
    char path[128];
    if (g == 0) snprintf(path, sizeof path, DIR "/factory.model");
    else snprintf(path, sizeof path, DIR "/models/gen-%llu.model", g);
    return load_file(path, m, sizeof *m) == (int)sizeof *m && pl_model_check(m) == 0 ? 0 : -1;
}

int main(void) {
    S = ps_attach(0, 1);
    if (!S) { perror("guardiand: shm"); return 1; }
    ORD = pl_fault_orders(&pl_skf6205);
    if (pk_open(&P, DIR "/stream.pack") != 0) { fprintf(stderr, "guardiand: no recordings\n"); return 1; }
    static pl_case mem[2 * PL_MAX_REPLAY];
    int nb = load_file(DIR "/memory.cases", mem, sizeof mem);
    for (int i = 0; nb > 0 && i < nb / (int)sizeof(pl_case); i++) {
        if (mem[i].tag & 0x8000) { if (naudit < PL_MAX_REPLAY) audit[naudit++] = mem[i]; }
        else if (nreplay < PL_MAX_REPLAY) replay[nreplay++] = mem[i];
    }
    /* model store: factory model in slot 0; a promoted model survives reboots */
    pl_model fac;
    if (load_model_gen(0, &fac) != 0) { fprintf(stderr, "guardiand: bad factory model\n"); return 1; }
    if (atomic_load(&S->active_slot) < 0 || S->slot[atomic_load(&S->active_slot)].magic != PL_MAGIC) {
        S->slot[0] = fac;
        atomic_store(&S->previous_slot, -1);
        atomic_store(&S->shadow_slot, -1);
        atomic_store(&S->active_slot, 0);
        char buf[32] = "";
        unsigned long long g = 0;
        pl_model m;
        if (load_file(DIR "/models/active", buf, sizeof buf - 1) > 0 && sscanf(buf, "%llu", &g) == 1 && g > 0 &&
            load_model_gen(g, &m) == 0) {
            S->slot[1] = m;
            atomic_store(&S->previous_slot, 0);
            atomic_store(&S->active_slot, 1);
        }
    } else {
        atomic_store(&S->shadow_slot, -1); /* restarted: an unfinished shadow trial is abandoned */
    }
    ps_event_log(S, PS_EV_INFO, 0, "guardiand: active gen %llu; memory %d replay + %d audit cases; %u recordings",
                 (unsigned long long)S->slot[atomic_load(&S->active_slot)].generation, nreplay, naudit, P.count);

    progress_chid = ChannelCreate(0);
    pthread_t tp, tw, td;
    pthread_create(&tp, NULL, progress_thread, NULL);
    pthread_create(&td, NULL, watchdog_thread, NULL);
    pthread_create(&tw, NULL, worker, NULL);

    ps_set_fifo(40);
    name_attach_t *att = name_attach(NULL, PS_GUARD_NAME, 0);
    if (!att) { perror("guardiand: name_attach"); return 1; }
    for (;;) {
        ps_msg_cmd m;
        int rcvid = MsgReceive(att->chid, &m, sizeof m, NULL);
        if (rcvid <= 0) continue;
        if (m.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (m.type != PS_MSG_CMD) { MsgError(rcvid, ENOSYS); continue; }
        m.text[sizeof m.text - 1] = 0;
        ps_reply_cmd r = {0, ""};
        char a1[32] = "", a2[32] = "";
        int k = sscanf(m.text, "%31s %31s", a1, a2);
        int st = atomic_load(&S->learn.state);
        int busy = st == PS_LS_LEARNING || st == PS_LS_CHECKING || st == PS_LS_SHADOW;
        if (k >= 1 && (strcmp(a1, "teach") == 0 || strcmp(a1, "rollback") == 0)) {
            const char *kind = strcmp(a1, "rollback") == 0 ? "rollback" : k == 2 ? a2 : "honest";
            if (busy) { r.status = -1; snprintf(r.text, sizeof r.text, "busy: a lesson is in progress"); }
            else {
                pthread_mutex_lock(&mtx);
                snprintf(pending, sizeof pending, "%s", kind);
                pthread_cond_signal(&cv);
                pthread_mutex_unlock(&mtx);
                snprintf(r.text, sizeof r.text, "queued: %s", kind);
            }
        } else {
            r.status = -1;
            snprintf(r.text, sizeof r.text, "usage: teach [honest|poison|mislabel|runaway|corrupt] | rollback");
        }
        MsgReply(rcvid, EOK, &r, sizeof r);
    }
}
