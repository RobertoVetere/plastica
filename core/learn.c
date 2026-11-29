/*
 * On-device learner: class-balanced multinomial logistic regression on the physics features, full batch Adam.
 * Two protections against forgetting: replay (cases the device already trusts are trained on together with
 * the new lesson) and an L2 anchor towards the parent model. A ridge term keeps the head simple, which is what
 * lets twenty cases generalise to speeds and sensors they never came from.
 * The work is cut into steps of fixed cost so that the scheduler can bound and preempt it.
 */
#include <math.h>
#include <string.h>

#include "plastica.h"

#define NP (PL_NC * PL_NF + PL_NC)

pl_learn_cfg pl_learn_default(void) {
    pl_learn_cfg c = {400, 0.05f, 0.02f, 0.0f, 0.0f, 4.0f, 12345u};
    return c;
}

static float *params(pl_model *m) { return &m->w[0][0]; } /* w then b: contiguous */

int pl_learn_begin(pl_learner *L, const pl_model *parent, const pl_case *teach, int nteach,
                   const pl_case *replay, int nreplay, const pl_learn_cfg *cfg) {
    if (pl_model_check(parent) != 0 || nteach < 0 || nteach > PL_MAX_TEACH || nreplay < 0 ||
        nreplay > PL_MAX_REPLAY || nteach + nreplay == 0)
        return -1;
    memset(L, 0, sizeof *L);
    L->cfg = cfg ? *cfg : pl_learn_default();
    L->parent = *parent;
    L->cand = *parent;
    /* class balance: inside each group every class present weighs the same */
    int cnt_t[PL_NC] = {0}, cnt_r[PL_NC] = {0};
    for (int i = 0; i < nteach; i++) cnt_t[teach[i].label % PL_NC]++;
    for (int i = 0; i < nreplay; i++) cnt_r[replay[i].label % PL_NC]++;
    for (int i = 0; i < nteach; i++) {
        L->cases[L->n] = teach[i];
        L->cases[L->n].label %= PL_NC;
        L->weight[L->n++] = 1.0f / (float)cnt_t[teach[i].label % PL_NC];
    }
    for (int i = 0; i < nreplay; i++) {
        L->cases[L->n] = replay[i];
        L->cases[L->n].label %= PL_NC;
        L->weight[L->n++] = L->cfg.replay_weight / (float)cnt_r[replay[i].label % PL_NC];
    }
    /* per-class total weight, then normalised to sum 1 */
    float cls[PL_NC] = {0}, wsum = 0;
    for (int i = 0; i < L->n; i++) cls[L->cases[i].label] += L->weight[i];
    int present = 0;
    for (int c = 0; c < PL_NC; c++) present += cls[c] > 0;
    for (int i = 0; i < L->n; i++) L->weight[i] /= cls[L->cases[i].label] * (float)present;
    for (int i = 0; i < L->n; i++) wsum += L->weight[i];
    for (int i = 0; i < L->n; i++) L->weight[i] /= wsum;
    L->rng = L->cfg.seed;
    return 0;
}

int pl_learn_run(pl_learner *L, int max_steps) {
    const float b1 = 0.9f, b2 = 0.999f, eps = 1e-8f;
    float grad[NP];
    pl_model *m = &L->cand;
    float *p = params(m);
    const float *p0 = params(&L->parent);
    for (int s = 0; s < max_steps && L->step < L->cfg.iterations; s++, L->step++) {
        memset(grad, 0, sizeof grad);
        float (*gw)[PL_NF] = (float (*)[PL_NF])grad;
        float *gb = grad + PL_NC * PL_NF;
        float loss = 0;
        for (int n = 0; n < L->n; n++) {
            const pl_case *c = &L->cases[n];
            float w = L->weight[n], x[PL_NF], z[PL_NC], zmax = -1e30f, se = 0;
            for (int i = 0; i < PL_NF; i++) x[i] = (c->f[i] - m->mu[i]) * m->inv_sd[i];
            for (int k = 0; k < PL_NC; k++) {
                float a = m->b[k];
                for (int i = 0; i < PL_NF; i++) a += m->w[k][i] * x[i];
                z[k] = a;
                if (a > zmax) zmax = a;
            }
            for (int k = 0; k < PL_NC; k++) { z[k] = expf(z[k] - zmax); se += z[k]; }
            for (int k = 0; k < PL_NC; k++) {
                float pr = z[k] / se, dz = w * (pr - (k == c->label ? 1.0f : 0.0f));
                if (k == c->label) loss -= w * logf(pr + 1e-12f);
                gb[k] += dz;
                for (int i = 0; i < PL_NF; i++) gw[k][i] += dz * x[i];
            }
        }
        float t = (float)(L->step + 1), c1 = 1.0f - powf(b1, t), c2 = 1.0f - powf(b2, t);
        for (int i = 0; i < NP; i++) {
            int row = i < PL_NC * PL_NF ? i / PL_NF : i - PL_NC * PL_NF;
            float anchor = L->cfg.l2_anchor + ((L->parent.class_mask >> row) & 1u ? L->cfg.anchor_known : 0.0f);
            float g = grad[i] + anchor * (p[i] - p0[i]);
            if (i < PL_NC * PL_NF) g += L->cfg.l2 * p[i];
            L->m1[i] = b1 * L->m1[i] + (1 - b1) * g;
            L->v1[i] = b2 * L->v1[i] + (1 - b2) * g * g;
            p[i] -= L->cfg.lr * (L->m1[i] / c1) / (sqrtf(L->v1[i] / c2) + eps);
        }
        L->loss = loss;
    }
    return L->step >= L->cfg.iterations;
}

/* Recall of class c on the replay part of the training set. */
static float replay_recall(const pl_learner *L, const pl_model *m, int c, int first_replay) {
    int n = 0, ok = 0;
    for (int i = first_replay; i < L->n; i++) {
        if (L->cases[i].label != c) continue;
        n++;
        ok += pl_infer(m, L->cases[i].f, NULL) == c;
    }
    return n ? (float)ok / (float)n : 1.0f;
}

void pl_learn_finish(pl_learner *L, uint64_t generation, pl_model *out) {
    /* Self-check on the replay memory: a newly taught class may not take over cases of a class the parent
     * already recognised there. If it does, the new class's bias is lowered step by step until the parent's
     * recall on the replay is restored (or 40 steps). The guardian later audits on memory the learner never saw. */
    int first_replay = 0;
    for (int i = 0; i < L->n; i++)
        if (L->cases[i].origin != PL_ORIGIN_OPERATOR) { first_replay = i; break; }
    uint32_t newmask = 0;
    for (int i = 0; i < first_replay; i++) newmask |= 1u << L->cases[i].label;
    newmask &= ~L->parent.class_mask;
    for (int it = 0; it < 40 && newmask; it++) {
        int bad = 0;
        for (int c = 0; c < PL_NC; c++)
            if ((L->parent.class_mask >> c) & 1u)
                bad |= replay_recall(L, &L->cand, c, first_replay) < replay_recall(L, &L->parent, c, first_replay);
        if (!bad) break;
        for (int c = 0; c < PL_NC; c++)
            if ((newmask >> c) & 1u) L->cand.b[c] -= 0.1f;
    }
    *out = L->cand;
    out->parent = L->parent.generation;
    out->generation = generation;
    for (int i = 0; i < L->n; i++) out->class_mask |= 1u << L->cases[i].label;
    pl_model_seal(out);
}
