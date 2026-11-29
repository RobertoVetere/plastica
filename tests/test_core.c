/* Host unit tests of the Plastica core (the same C that runs on QNX). Build and run: make -C tests */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/plastica.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); fails++; } else printf("ok   %s\n", msg); } while (0)

static pl_scratch scr;

/* synthetic bearing: noise + resonance bursts at a fault rate */
static void synth(float *x, int n, float fs, float rate_hz, float amp, unsigned seed) {
    srand(seed);
    for (int i = 0; i < n; i++) x[i] = 0.02f * ((float)rand() / RAND_MAX - 0.5f);
    if (rate_hz <= 0) return;
    float period = fs / rate_hz;
    for (float t0 = 0; t0 < n; t0 += period)
        for (int k = 0; k < 200 && (int)t0 + k < n; k++)
            x[(int)t0 + k] += amp * expf(-k / 30.0f) * sinf(2 * (float)M_PI * 4000.0f * k / fs);
}

int main(void) {
    static float x[16384];
    pl_orders o = pl_fault_orders(&pl_skf6205);
    CHECK(fabsf(o.bpfi - 5.415f) < 0.01f && fabsf(o.bpfo - 3.585f) < 0.01f, "SKF 6205 fault orders (BPFI 5.415, BPFO 3.585)");

    float fr = 1772 / 60.0f, f_ir[PL_NF], f_ok[PL_NF], f_or[PL_NF], again[PL_NF];
    synth(x, 16384, 48000, o.bpfi * fr, 1.0f, 1);
    CHECK(pl_features(x, 16384, 48000, fr, &o, &scr, f_ir) == 0, "features on a 48 kHz window");
    pl_features(x, 16384, 48000, fr, &o, &scr, again);
    CHECK(memcmp(f_ir, again, sizeof again) == 0, "features are deterministic");
    synth(x, 16384, 48000, 0, 0, 2);
    pl_features(x, 16384, 48000, fr, &o, &scr, f_ok);
    synth(x, 16384, 48000, o.bpfo * fr, 1.0f, 3);
    pl_features(x, 16384, 48000, fr, &o, &scr, f_or);
    CHECK(f_ir[3] > f_ok[3] + 2 && f_ir[3] > f_ir[5], "inner-race impacts raise the inner-race score only");
    CHECK(f_or[5] > f_ok[5] + 2 && f_or[5] > f_or[3], "outer-race impacts raise the outer-race score only");
    CHECK(pl_features(x, 1000, 48000, fr, &o, &scr, again) == -1, "rejects a window that is not a power of two");

    /* model: seal, tamper, check */
    pl_model m;
    memset(&m, 0, sizeof m);
    for (int i = 0; i < PL_NF; i++) m.inv_sd[i] = 1;
    m.class_mask = 0x0B;
    pl_model_seal(&m);
    CHECK(pl_model_check(&m) == 0, "sealed model passes its check");
    pl_model t = m;
    ((unsigned char *)&t.w[2][5])[1] ^= 0x10;
    CHECK(pl_model_check(&t) != 0, "one flipped bit is detected (CRC-32)");
    t = m;
    t.b[1] = NAN;
    pl_model_seal(&t);
    CHECK(pl_model_check(&t) != 0, "non-finite weights are refused even with a valid CRC");

    /* learner: three known classes, then a lesson that adds a fourth */
    pl_case mem[60], lesson[20];
    for (int i = 0; i < 60; i++) {
        int c = (int[]){PL_NORMAL, PL_IR, PL_OR}[i % 3];
        memset(&mem[i], 0, sizeof mem[i]);
        for (int k = 0; k < PL_NF; k++) mem[i].f[k] = 0.3f * (float)((i * 7 + k * 3) % 11) / 11.0f;
        mem[i].f[c] += 3.0f;
        mem[i].label = (unsigned char)c;
        mem[i].tag = i % 2 ? 0x8000 : 0;
    }
    pl_case replay[30], audit[30];
    int nr = 0, na = 0;
    for (int i = 0; i < 60; i++) { if (mem[i].tag) audit[na++] = mem[i]; else replay[nr++] = mem[i]; }
    static pl_learner L;
    pl_learn_cfg cfg = pl_learn_default();
    CHECK(pl_learn_begin(&L, &m, NULL, 0, replay, nr, &cfg) == 0, "factory training starts");
    while (!pl_learn_run(&L, 25)) {}
    pl_model v1;
    pl_learn_finish(&L, 0, &v1);
    pl_eval e;
    pl_evaluate(&v1, audit, na, &e);
    CHECK(e.balanced_acc > 0.95f, "factory model learns three classes");
    for (int i = 0; i < 20; i++) {
        int c = i % 4;
        memset(&lesson[i], 0, sizeof lesson[i]);
        for (int k = 0; k < PL_NF; k++) lesson[i].f[k] = 0.3f * (float)((i * 5 + k) % 7) / 7.0f;
        lesson[i].f[c == PL_BALL ? 4 : c] += 3.0f;
        lesson[i].label = (unsigned char)c;
        lesson[i].origin = PL_ORIGIN_OPERATOR;
    }
    CHECK(pl_learn_begin(&L, &v1, lesson, 20, replay, nr, &cfg) == 0, "lesson starts");
    int slices = 0;
    while (!pl_learn_run(&L, 10)) slices++;
    CHECK(slices == cfg.iterations / 10 - 1, "learning runs in fixed slices of bounded work");
    pl_model v2;
    pl_learn_finish(&L, 1, &v2);
    CHECK(v2.class_mask == 0x0F && v2.parent == 0 && v2.generation == 1, "candidate knows the new class and its lineage");
    float cv[PL_NC] = {1, 1, 1, 1};
    pl_guard_report r;
    pl_guard_cfg g = pl_guard_default();
    CHECK(pl_guard_check(&g, &v1, &v2, audit, na, lesson, 20, cv, &r) == PL_VERDICT_ACCEPT, "guardian accepts an honest lesson");
    pl_case bad[20];
    memcpy(bad, lesson, sizeof bad);
    for (int i = 0; i < 20; i++) if (bad[i].label == PL_IR) bad[i].label = PL_OR;
    CHECK(pl_guard_check(&g, &v1, &v2, audit, na, bad, 20, cv, &r) == PL_VERDICT_INCONSISTENT, "guardian refuses a mislabelled lesson");
    float weak[PL_NC] = {1, 1, 0.2f, 1};
    CHECK(pl_guard_check(&g, &v1, &v2, audit, na, lesson, 20, weak, &r) == PL_VERDICT_DID_NOT_LEARN, "guardian refuses a class that was not really learned");
    t = v2;
    ((unsigned char *)&t.b[0])[0] ^= 1;
    CHECK(pl_guard_check(&g, &v1, &t, audit, na, lesson, 20, cv, &r) == PL_VERDICT_CORRUPT, "guardian refuses a corrupted candidate");

    printf("%s: %d failure(s)\n", fails ? "FAILED" : "PASSED", fails);
    return fails != 0;
}
