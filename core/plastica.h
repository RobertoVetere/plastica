/*
 * Plastica core: on-device few-shot learning for real-time condition monitoring.
 *
 * Portable C11. No dynamic allocation, no locks and bounded execution time in every function that runs in
 * a real-time path (pl_features, pl_infer). The learner (pl_learn_*) runs in bounded slices so that a
 * scheduler can preempt and budget it. The same code builds for QNX OS 8.0 (qcc) and for a Linux/macOS
 * host (unit tests and offline evaluation).
 */
#ifndef PLASTICA_H
#define PLASTICA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ classes and sizes */

#define PL_NC 4               /* Normal, inner race, ball, outer race */
#define PL_NF 16              /* physics features per window */
#define PL_NMAX 16384         /* largest window (power of two) */
#define PL_NBANDS 5           /* demodulation bands */
#define PL_MAGIC 0x504C5354u  /* "PLST" */

enum { PL_NORMAL = 0, PL_IR = 1, PL_BALL = 2, PL_OR = 3 };
extern const char *const pl_class_name[PL_NC];
extern const char *const pl_feature_name[PL_NF];

/* ------------------------------------------------------------------ machine geometry */

/* Rolling-element bearing geometry. Fault frequencies are expressed in orders of the shaft speed, so the same
 * model follows the machine when it changes speed: this is what lets it generalise to speeds it never saw. */
typedef struct {
    int n_balls;
    float ball_d;   /* ball diameter */
    float pitch_d;  /* pitch diameter, same unit */
    float contact;  /* contact angle, rad */
} pl_bearing;

typedef struct {
    float bpfo, bpfi, bsf, ftf; /* orders of the shaft frequency */
} pl_orders;

pl_orders pl_fault_orders(const pl_bearing *b);
extern const pl_bearing pl_skf6205; /* drive-end bearing of the public CWRU test rig */

/* ------------------------------------------------------------------ feature front end */

/* Scratch memory for one feature extraction. Owned by the caller (static or stack of a real-time thread). */
typedef struct {
    float re[PL_NMAX], im[PL_NMAX];   /* spectrum of the raw window */
    float er[PL_NMAX], ei[PL_NMAX];   /* analytic signal / envelope spectrum */
    float tw_re[PL_NMAX / 2], tw_im[PL_NMAX / 2];
    int tw_n;
} pl_scratch;

/* Extracts PL_NF physics features from one vibration window.
 * x: n samples (n power of two, 1024..PL_NMAX), fs: sample rate (Hz), shaft_hz: shaft speed from the encoder.
 * Returns 0 on success, -1 on bad arguments. Bounded time: O(n log n), independent of the data. */
int pl_features(const float *x, int n, float fs, float shaft_hz, const pl_orders *ord, pl_scratch *s,
                float out[PL_NF]);

/* ------------------------------------------------------------------ model */

/* A deployable model is one flat, self-describing, checksummed block. It is swapped as a whole. */
typedef struct {
    uint32_t magic;
    uint32_t size;          /* sizeof(pl_model) */
    uint64_t generation;    /* monotonically increasing; 0 = factory model */
    uint64_t parent;        /* generation it was learned from */
    uint32_t class_mask;    /* classes this model has been taught */
    uint32_t reserved;
    float mu[PL_NF], inv_sd[PL_NF];                 /* input standardisation */
    float w[PL_NC][PL_NF], b[PL_NC];                /* linear head: few cases, so few parameters */
    uint32_t crc;           /* CRC-32 of everything above */
} pl_model;

uint32_t pl_crc32(const void *p, size_t n);
void pl_model_seal(pl_model *m);           /* fills size, magic and crc */
int pl_model_check(const pl_model *m);     /* 0 if intact and all weights finite */

/* Forward pass. probs may be NULL. Returns the predicted class. Bounded time, no allocation. */
int pl_infer(const pl_model *m, const float f[PL_NF], float probs[PL_NC]);

/* ------------------------------------------------------------------ labelled cases and evaluation */

typedef struct {
    float f[PL_NF];
    uint8_t label;
    uint8_t origin;   /* PL_ORIGIN_* */
    uint16_t tag;     /* free: e.g. index of the recording */
} pl_case;

enum { PL_ORIGIN_FACTORY = 0, PL_ORIGIN_OPERATOR = 1, PL_ORIGIN_LIVE = 2 };

typedef struct {
    int n;
    int confusion[PL_NC][PL_NC];   /* [truth][pred] */
    float recall[PL_NC];
    float balanced_acc;            /* over classes present */
    int false_alarms, healthy;     /* healthy cases predicted as a fault */
    int missed, faulty;            /* faulty cases predicted healthy */
} pl_eval;

void pl_evaluate(const pl_model *m, const pl_case *c, int n, pl_eval *e);

/* ------------------------------------------------------------------ learner */

#define PL_MAX_TEACH 64     /* labelled cases from an operator in one lesson */
#define PL_MAX_REPLAY 256   /* memory of earlier cases, kept on the device */

typedef struct {
    int iterations;      /* total optimisation steps */
    float lr;
    float l2;            /* ridge: keeps the head simple, which is what generalises to unseen speeds */
    float l2_anchor;     /* pull towards the parent model: protects what it already knows */
    float anchor_known;  /* extra pull on the rows of classes the parent already knows */
    float replay_weight; /* weight of the memory relative to the new cases */
    uint32_t seed;
} pl_learn_cfg;

pl_learn_cfg pl_learn_default(void);

typedef struct {
    pl_learn_cfg cfg;
    pl_model parent, cand;
    pl_case cases[PL_MAX_TEACH + PL_MAX_REPLAY];
    float weight[PL_MAX_TEACH + PL_MAX_REPLAY];
    int n;
    int step;
    uint32_t rng;
    float loss;
    /* Adam moments for every trainable float of the head (w, b) */
    float m1[PL_NC * PL_NF + PL_NC];
    float v1[PL_NC * PL_NF + PL_NC];
} pl_learner;

/* Starts a lesson: parent model, the operator's new cases and the device's memory (replay). */
int pl_learn_begin(pl_learner *L, const pl_model *parent, const pl_case *teach, int nteach,
                   const pl_case *replay, int nreplay, const pl_learn_cfg *cfg);
/* Runs at most max_steps optimisation steps. Returns 1 when finished, 0 if more work remains. Each step costs
 * O(n_cases * model size): a fixed, known amount of work. */
int pl_learn_run(pl_learner *L, int max_steps);
/* Seals the candidate (generation = parent + 1). */
void pl_learn_finish(pl_learner *L, uint64_t generation, pl_model *out);

/* ------------------------------------------------------------------ guardian */

typedef struct {
    float min_new_recall;       /* each newly taught class must reach this on held-out lesson cases */
    float max_old_drop;         /* no previously known class may lose more recall than this on the memory */
    int max_false_alarms;       /* on healthy memory cases */
    float min_balanced_acc;     /* on memory + lesson */
    int health_check;           /* condition monitoring: class 0 is "healthy"; check labels against vibration */
} pl_guard_cfg;

pl_guard_cfg pl_guard_default(void);

typedef enum {
    PL_VERDICT_ACCEPT = 0,
    PL_VERDICT_CORRUPT,          /* checksum or non-finite weights */
    PL_VERDICT_FORGETS,          /* a known class lost recall on the memory */
    PL_VERDICT_FALSE_ALARMS,     /* healthy machines flagged */
    PL_VERDICT_DID_NOT_LEARN,    /* the new class is still not recognised */
    PL_VERDICT_INCONSISTENT,     /* lesson contradicts the memory (poisoned or mislabelled) */
} pl_verdict;

extern const char *const pl_verdict_name[];

typedef struct {
    pl_verdict verdict;
    pl_eval old_on_memory, cand_on_memory, cand_on_holdout;
    uint32_t new_classes;
    char reason[160];
} pl_guard_report;

/* Decides whether a candidate may replace the active model.
 *   memory    : cases the device already trusts and the learner never trained on (the audit half).
 *   lesson    : the operator's cases (checked for consistency with what the device knows).
 *   cv_recall : per-class recall of the lesson measured by cross-validation (each lesson case predicted by a
 *               model that did not train on it); this is how "did it really learn the new class" is judged. */
pl_verdict pl_guard_check(const pl_guard_cfg *g, const pl_model *active, const pl_model *cand,
                          const pl_case *memory, int nmemory, const pl_case *lesson, int nlesson,
                          const float cv_recall[PL_NC], pl_guard_report *r);

#ifdef __cplusplus
}
#endif
#endif
