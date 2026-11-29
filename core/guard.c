/*
 * Guardian rules. A candidate replaces the active model only if it is intact, it learned what it was taught on
 * cases it never trained on, it did not forget anything the device already knew, and it raises no false
 * alarms on healthy machines. Every rule is evaluated on data the learner cannot influence.
 */
#include <stdio.h>
#include <string.h>

#include "plastica.h"

const char *const pl_verdict_name[] = {"accept", "corrupt", "forgets", "false_alarms", "did_not_learn",
                                       "inconsistent"};

pl_guard_cfg pl_guard_default(void) {
    pl_guard_cfg g = {0.40f, 0.05f, 0, 0.80f, 1};
    return g;
}

pl_verdict pl_guard_check(const pl_guard_cfg *g, const pl_model *active, const pl_model *cand,
                          const pl_case *memory, int nmemory, const pl_case *holdout, int nholdout,
                          const float cv_recall[PL_NC], pl_guard_report *r) {
    memset(r, 0, sizeof *r);
    if (pl_model_check(cand) != 0) {
        snprintf(r->reason, sizeof r->reason, "checksum or non-finite weights");
        return r->verdict = PL_VERDICT_CORRUPT;
    }
    pl_evaluate(active, memory, nmemory, &r->old_on_memory);
    pl_evaluate(cand, memory, nmemory, &r->cand_on_memory);
    pl_evaluate(cand, holdout, nholdout, &r->cand_on_holdout);

    /* A lesson case labelled with a class the device already knows, for which the trusted model is sure of a
     * DIFFERENT known class, contradicts the memory: the lesson is mislabelled or poisoned. One such case can be
     * an honest mistake; two or more, or more than a fifth of the known-class cases, and the lesson is refused. */
    int known = 0, contra = 0, worst_label = -1, worst_pred = -1;
    for (int i = 0; i < nholdout; i++) {
        int c = holdout[i].label;
        if (!(active->class_mask & (1u << c))) continue; /* new classes are allowed to surprise the old model */
        known++;
        float pr[PL_NC];
        int p = pl_infer(active, holdout[i].f, pr);
        if (p != c && (active->class_mask & (1u << p)) && pr[p] >= 0.7f) {
            contra++;
            worst_label = c;
            worst_pred = p;
        }
    }
    if (contra >= 2 && contra * 5 > known) {
        snprintf(r->reason, sizeof r->reason,
                 "%d of %d lesson cases contradict the trusted model (labelled %s, clearly %s)", contra, known,
                 pl_class_name[worst_label], pl_class_name[worst_pred]);
        return r->verdict = PL_VERDICT_INCONSISTENT;
    }
    /* Health sanity, model-free: a case labelled as a fault whose three nearest trusted cases (standardised
     * physics features) are all healthy looks healthy, and vice versa. This catches poison aimed at classes the
     * device does not know yet, which the trusted model cannot judge. */
    int sus = 0, nfault = 0, nhealthy = 0;
    for (int i = 0; i < nholdout && nmemory >= 3 && g->health_check; i++) {
        float d[3] = {1e30f, 1e30f, 1e30f};
        int lab[3] = {-1, -1, -1};
        for (int k = 0; k < nmemory; k++) {
            float dd = 0;
            for (int f = 0; f < PL_NF; f++) {
                float z = (holdout[i].f[f] - memory[k].f[f]) * active->inv_sd[f];
                dd += z * z;
            }
            for (int q = 0; q < 3; q++)
                if (dd < d[q]) {
                    for (int u = 2; u > q; u--) { d[u] = d[u - 1]; lab[u] = lab[u - 1]; }
                    d[q] = dd;
                    lab[q] = memory[k].label;
                    break;
                }
        }
        int healthy_nn = (lab[0] == PL_NORMAL) + (lab[1] == PL_NORMAL) + (lab[2] == PL_NORMAL);
        int c = holdout[i].label;
        if (c != PL_NORMAL) { nfault++; if (healthy_nn == 3) sus++; }
        else { nhealthy++; if (healthy_nn <= 1) sus++; }
    }
    if (sus >= 2 && sus * 5 > nfault + nhealthy) {
        snprintf(r->reason, sizeof r->reason,
                 "%d of %d lesson cases are labelled against their vibration: they look like the opposite health state",
                 sus, nfault + nhealthy);
        return r->verdict = PL_VERDICT_INCONSISTENT;
    }
    int allowed = r->old_on_memory.false_alarms > g->max_false_alarms ? r->old_on_memory.false_alarms : g->max_false_alarms;
    if (r->cand_on_memory.false_alarms > allowed) {
        snprintf(r->reason, sizeof r->reason, "%d healthy cases of the memory flagged as faults (trusted model: %d)",
                 r->cand_on_memory.false_alarms, r->old_on_memory.false_alarms);
        return r->verdict = PL_VERDICT_FALSE_ALARMS;
    }
    for (int c = 0; c < PL_NC; c++) {
        float before = r->old_on_memory.recall[c], after = r->cand_on_memory.recall[c];
        if (before < 0) continue;
        if (after < before - g->max_old_drop) {
            snprintf(r->reason, sizeof r->reason, "forgets %s: recall on memory %.0f%% -> %.0f%%",
                     pl_class_name[c], 100 * before, 100 * after);
            return r->verdict = PL_VERDICT_FORGETS;
        }
    }
    r->new_classes = cand->class_mask & ~active->class_mask;
    for (int c = 0; c < PL_NC; c++) {
        if (!(r->new_classes & (1u << c))) continue;
        float rc = cv_recall ? cv_recall[c] : r->cand_on_holdout.recall[c];
        if (rc < g->min_new_recall) {
            snprintf(r->reason, sizeof r->reason, "new class %s: only %.0f%% of its lesson cases recognised when held out",
                     pl_class_name[c], rc < 0 ? 0.0f : 100 * rc);
            return r->verdict = PL_VERDICT_DID_NOT_LEARN;
        }
    }
    snprintf(r->reason, sizeof r->reason, "%s%s%s%s, nothing forgotten, %d false alarms on the audit memory",
             r->new_classes ? "learned" : "no new class", r->new_classes & 2 ? " inner_race" : "",
             r->new_classes & 4 ? " ball" : "", r->new_classes & 8 ? " outer_race" : "",
             r->cand_on_memory.false_alarms);
    return r->verdict = PL_VERDICT_ACCEPT;
}
