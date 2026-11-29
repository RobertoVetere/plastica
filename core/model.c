/* Model block, checksum, forward pass and evaluation. */
#include <math.h>
#include <string.h>

#include "plastica.h"

uint32_t pl_crc32(const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= b[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

void pl_model_seal(pl_model *m) {
    m->magic = PL_MAGIC;
    m->size = (uint32_t)sizeof(pl_model);
    m->crc = pl_crc32(m, offsetof(pl_model, crc));
}

int pl_model_check(const pl_model *m) {
    if (m->magic != PL_MAGIC || m->size != sizeof(pl_model)) return -1;
    if (pl_crc32(m, offsetof(pl_model, crc)) != m->crc) return -1;
    const float *f = m->mu;
    size_t nf = (offsetof(pl_model, crc) - offsetof(pl_model, mu)) / sizeof(float);
    for (size_t i = 0; i < nf; i++)
        if (!isfinite(f[i])) return -1;
    return 0;
}

int pl_infer(const pl_model *m, const float f[PL_NF], float probs[PL_NC]) {
    float z[PL_NC];
    int best = 0;
    for (int c = 0; c < PL_NC; c++) {
        float a = m->b[c];
        for (int i = 0; i < PL_NF; i++) a += m->w[c][i] * (f[i] - m->mu[i]) * m->inv_sd[i];
        z[c] = a;
        if (a > z[best]) best = c;
    }
    if (probs) {
        float s = 0;
        for (int c = 0; c < PL_NC; c++) { probs[c] = expf(z[c] - z[best]); s += probs[c]; }
        for (int c = 0; c < PL_NC; c++) probs[c] /= s;
    }
    return best;
}

void pl_evaluate(const pl_model *m, const pl_case *c, int n, pl_eval *e) {
    memset(e, 0, sizeof *e);
    e->n = n;
    for (int i = 0; i < n; i++) {
        int p = pl_infer(m, c[i].f, NULL), t = c[i].label;
        e->confusion[t][p]++;
        if (t == PL_NORMAL) { e->healthy++; if (p != PL_NORMAL) e->false_alarms++; }
        else { e->faulty++; if (p == PL_NORMAL) e->missed++; }
    }
    float acc = 0;
    int present = 0;
    for (int t = 0; t < PL_NC; t++) {
        int tot = 0;
        for (int p = 0; p < PL_NC; p++) tot += e->confusion[t][p];
        e->recall[t] = tot ? (float)e->confusion[t][t] / (float)tot : -1.0f;
        if (tot) { acc += e->recall[t]; present++; }
    }
    e->balanced_acc = present ? acc / (float)present : 0.0f;
}
