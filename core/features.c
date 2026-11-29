/*
 * Physics front end: envelope analysis of a bearing vibration window.
 *
 * A defect on a race or a ball produces a short impact every time a ball rolls over it. The impacts excite a
 * structural resonance (kHz), and the impact RATE is the signature: inner race (BPFI), outer race (BPFO) or ball
 * spin (2 x BSF), all proportional to the shaft speed. Envelope analysis band-passes the resonance, takes the
 * magnitude of the analytic signal and looks for those rates in the spectrum of the envelope.
 *
 * Everything is O(n log n) with fixed loop bounds: the cost of a window does not depend on what is in it.
 */
#include <math.h>
#include <string.h>

#include "plastica.h"

const char *const pl_class_name[PL_NC] = {"normal", "inner_race", "ball", "outer_race"};
const char *const pl_feature_name[PL_NF] = {
    "log_rms",  "log_kurtosis", "crest",    "ir_score", "ball_score", "or_score",  "ir_low",    "ball_low",
    "or_low",   "e_0_1k",       "e_1_3k",   "e_3_5k",   "env_peak",   "shaft_1x",  "ball_cage", "ir_sideband"};

const pl_bearing pl_skf6205 = {9, 0.3126f, 1.537f, 0.0f};

pl_orders pl_fault_orders(const pl_bearing *b) {
    float r = b->ball_d / b->pitch_d * cosf(b->contact);
    pl_orders o;
    o.bpfo = (float)b->n_balls / 2.0f * (1.0f - r);
    o.bpfi = (float)b->n_balls / 2.0f * (1.0f + r);
    o.bsf = b->pitch_d / (2.0f * b->ball_d) * (1.0f - r * r);
    o.ftf = 0.5f * (1.0f - r);
    return o;
}

/* ------------------------------------------------------------------ FFT (iterative radix-2, in place) */

static void twiddles(pl_scratch *s, int n) {
    if (s->tw_n == n) return;
    for (int k = 0; k < n / 2; k++) {
        double a = -2.0 * M_PI * k / n;
        s->tw_re[k] = (float)cos(a);
        s->tw_im[k] = (float)sin(a);
    }
    s->tw_n = n;
}

static void fft(float *re, float *im, int n, const pl_scratch *s, int inverse) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int step = n / len, half = len >> 1;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = s->tw_re[k * step], wi = inverse ? -s->tw_im[k * step] : s->tw_im[k * step];
                float *ar = &re[i + k], *ai = &im[i + k], *br = &re[i + k + half], *bi = &im[i + k + half];
                float tr = *br * wr - *bi * wi, ti = *br * wi + *bi * wr;
                *br = *ar - tr; *bi = *ai - ti;
                *ar += tr; *ai += ti;
            }
        }
    }
}

/* ------------------------------------------------------------------ helpers */

#define ENV_LO_HZ 5.0f
#define ENV_HI_HZ 600.0f
#define ENV_MAXBINS 1024

typedef struct {
    float z[ENV_MAXBINS];  /* z-scored envelope spectrum on ENV_LO..ENV_HI */
    int k0, nb;            /* first bin and number of bins */
    float df;              /* Hz per bin */
} env_spec;

/* z at frequency f: max over +/- tolerance (speed estimate and slip are never exact) */
static float zat(const env_spec *e, float f) {
    if (f <= 0) return 0;
    float tol = 0.012f * f + 1.5f * e->df;
    int lo = (int)floorf((f - tol) / e->df) - e->k0, hi = (int)ceilf((f + tol) / e->df) - e->k0;
    if (lo < 0) lo = 0;
    if (hi > e->nb - 1) hi = e->nb - 1;
    float best = -10.0f;
    for (int k = lo; k <= hi; k++) best = e->z[k] > best ? e->z[k] : best;
    return lo <= hi ? best : 0.0f;
}

static float family(const env_spec *e, float base_hz) {
    /* harmonics 1..3, decreasing weights */
    return (1.0f * zat(e, base_hz) + 0.7f * zat(e, 2 * base_hz) + 0.5f * zat(e, 3 * base_hz)) / 2.2f;
}

/* Envelope spectrum of band [lo,hi] Hz, from the spectrum of the raw window held in s->re/im. */
static int envelope(pl_scratch *s, int n, float fs, float lo, float hi, env_spec *e) {
    float df = fs / (float)n;
    int klo = (int)(lo / df), khi = (int)(hi / df);
    if (khi >= n / 2) return -1;
    /* analytic signal of the band: keep positive frequencies inside the band only */
    memset(s->er, 0, sizeof(float) * (size_t)n);
    memset(s->ei, 0, sizeof(float) * (size_t)n);
    for (int k = klo; k <= khi; k++) { s->er[k] = s->re[k]; s->ei[k] = s->im[k]; }
    fft(s->er, s->ei, n, s, 1);
    /* envelope = |analytic|, mean removed, Hann window */
    double mean = 0;
    for (int i = 0; i < n; i++) {
        float m = sqrtf(s->er[i] * s->er[i] + s->ei[i] * s->ei[i]);
        s->er[i] = m;
        mean += m;
    }
    mean /= n;
    for (int i = 0; i < n; i++) {
        float w = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(n - 1));
        s->er[i] = (s->er[i] - (float)mean) * w;
        s->ei[i] = 0;
    }
    fft(s->er, s->ei, n, s, 0);
    e->df = df;
    e->k0 = (int)ceilf(ENV_LO_HZ / df);
    int k1 = (int)floorf(ENV_HI_HZ / df);
    e->nb = k1 - e->k0 + 1;
    if (e->nb > ENV_MAXBINS) e->nb = ENV_MAXBINS;
    double sum = 0, sq = 0;
    for (int k = 0; k < e->nb; k++) {
        int b = e->k0 + k;
        float m = sqrtf(s->er[b] * s->er[b] + s->ei[b] * s->ei[b]);
        e->z[k] = m;
        sum += m;
        sq += (double)m * m;
    }
    double mu = sum / e->nb, sd = sqrt(sq / e->nb - mu * mu) + 1e-12;
    for (int k = 0; k < e->nb; k++) e->z[k] = (float)((e->z[k] - mu) / sd);
    return 0;
}

static const float band_lo[PL_NBANDS] = {1000.0f, 3000.0f, 5500.0f, 10000.0f, 16000.0f};
static const float band_hi[PL_NBANDS] = {3000.0f, 5500.0f, 10000.0f, 16000.0f, 22000.0f};

int pl_features(const float *x, int n, float fs, float shaft_hz, const pl_orders *o, pl_scratch *s,
                float out[PL_NF]) {
    if (n < 1024 || n > PL_NMAX || (n & (n - 1)) || fs <= 0 || shaft_hz <= 0) return -1;
    twiddles(s, n);

    /* time-domain statistics */
    double mean = 0;
    for (int i = 0; i < n; i++) mean += x[i];
    mean /= n;
    double m2 = 0, m4 = 0, peak = 0;
    for (int i = 0; i < n; i++) {
        double d = x[i] - mean, d2 = d * d;
        m2 += d2;
        m4 += d2 * d2;
        if (fabs(d) > peak) peak = fabs(d);
    }
    m2 /= n;
    m4 /= n;
    double rms = sqrt(m2) + 1e-12;
    out[0] = (float)log(rms);
    out[1] = (float)log(m4 / (m2 * m2 + 1e-24));
    out[2] = (float)(peak / rms);

    /* spectrum of the raw window */
    for (int i = 0; i < n; i++) { s->re[i] = (float)(x[i] - mean); s->im[i] = 0; }
    fft(s->re, s->im, n, s, 0);
    /* energy distribution over the band every sensor in the fleet covers (0-5.5 kHz) */
    double eb[3] = {0, 0, 0}, df = fs / n;
    for (int k = 1; k < n / 2; k++) {
        double p = (double)s->re[k] * s->re[k] + (double)s->im[k] * s->im[k], f = k * df;
        if (f < 1000.0) eb[0] += p; else if (f < 3000.0) eb[1] += p; else if (f < 5500.0) eb[2] += p;
    }
    double et = eb[0] + eb[1] + eb[2] + 1e-12;
    for (int i = 0; i < 3; i++) out[9 + i] = (float)log((eb[i] + 1e-12) / et);

    float fr = shaft_hz;
    float f_ir = o->bpfi * fr, f_b = 2.0f * o->bsf * fr, f_or = o->bpfo * fr;
    float best[3] = {-10, -10, -10}, low[3] = {-10, -10, -10}, peakz = -10, s1x = -10, cage = -10, irsb = -10;
    float f_cage = o->ftf * fr, f_bsf = o->bsf * fr;
    env_spec e;
    for (int b = 0; b < PL_NBANDS; b++) {
        if (band_hi[b] > 0.95f * fs / 2.0f) continue;
        if (envelope(s, n, fs, band_lo[b], band_hi[b], &e) != 0) continue;
        float sc[3] = {family(&e, f_ir), 0.75f * family(&e, f_b) + 0.25f * zat(&e, f_bsf), family(&e, f_or)};
        for (int c = 0; c < 3; c++) {
            if (sc[c] > best[c]) best[c] = sc[c];
            if (b < 2 && sc[c] > low[c]) low[c] = sc[c];
        }
        for (int k = 0; k < e.nb; k++) peakz = e.z[k] > peakz ? e.z[k] : peakz;
        float v = zat(&e, fr); s1x = v > s1x ? v : s1x;
        v = 0.25f * (zat(&e, f_b - f_cage) + zat(&e, f_b + f_cage) + zat(&e, f_bsf - f_cage) + zat(&e, f_bsf + f_cage));
        cage = v > cage ? v : cage;
        v = 0.5f * (zat(&e, f_ir - fr) + zat(&e, f_ir + fr)); irsb = v > irsb ? v : irsb;
    }
    for (int c = 0; c < 3; c++) { out[3 + c] = best[c]; out[6 + c] = low[c]; }
    out[12] = peakz;
    out[13] = s1x;
    out[14] = cage;
    out[15] = irsb;
    for (int i = 0; i < PL_NF; i++)
        if (!isfinite(out[i])) out[i] = 0.0f;
    return 0;
}
