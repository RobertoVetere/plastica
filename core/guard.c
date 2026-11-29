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
    pl_guard_cfg g = {0.60f, 0.05f, 0, 0.80f};
    return g;
}

pl_verdict pl_guard_check(const pl_guard_cfg *g, const pl_model *active, const pl_model *cand,
                          const pl_case *memory, int nmemory, const pl_case *holdout, int nholdout,
                          pl_guard_report *r) {
    memset(r, 0, sizeof *r);
    if (pl_model_check(cand) != 0) {
        snprintf(r->reason, sizeof r->reason, "checksum or non-finite weights");
        return r->verdict = PL_VERDICT_CORRUPT;
    }
    pl_evaluate(active, memory, nmemory, &r->old_on_memory);
    pl_evaluate(cand, memory, nmemory, &r->cand_on_memory);
    pl_evaluate(cand, holdout, nholdout, &r->cand_on_holdout);

    /* Lesson labels for classes the device already knows must agree with what the memory says about them:
     * the active model is right on the memory, so if it confidently disagrees with most lesson labels of a
     * known class, the lesson is mislabelled or poisoned. */
    for (int c = 0; c < PL_NC; c++) {
        if (!(active->class_mask & (1u << c))) continue;
        int n = 0, agree = 0;
        for (int i = 0; i < nholdout; i++) {
            if (holdout[i].label != c) continue;
            float pr[PL_NC];
            int p = pl_infer(active, holdout[i].f, pr);
            n++;
            if (p == c || pr[p] < 0.9f) agree++;
        }
        if (n >= 2 && agree * 2 < n) {
            snprintf(r->reason, sizeof r->reason,
                     "lesson says %s but the trusted model is sure of something else for %d of %d cases",
                     pl_class_name[c], n - agree, n);
            return r->verdict = PL_VERDICT_INCONSISTENT;
        }
    }
    if (r->cand_on_memory.false_alarms > g->max_false_alarms) {
        snprintf(r->reason, sizeof r->reason, "%d healthy cases of the memory flagged as faults",
                 r->cand_on_memory.false_alarms);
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
        float rc = r->cand_on_holdout.recall[c];
        if (rc < g->min_new_recall) {
            snprintf(r->reason, sizeof r->reason, "new class %s only %.0f%% on held-out lesson cases",
                     pl_class_name[c], rc < 0 ? 0.0f : 100 * rc);
            return r->verdict = PL_VERDICT_DID_NOT_LEARN;
        }
    }
    snprintf(r->reason, sizeof r->reason, "learned %s%s%s, nothing forgotten, 0 false alarms",
             r->new_classes & 2 ? "inner_race " : "", r->new_classes & 4 ? "ball " : "",
             r->new_classes & 8 ? "outer_race " : "");
    return r->verdict = PL_VERDICT_ACCEPT;
}
