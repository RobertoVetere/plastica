"""Offline evaluation of the whole Plastica loop with the C core, on public CWRU data.

Scenario (fixed before looking at any test number):
  factory  : the machine maker trains model v1 on 1730/1750 rpm, 48 kHz, classes normal / inner / outer race.
             Ball faults are not in the factory data, so v1 cannot recognise them.
  device   : keeps a memory of trusted factory cases: one half is replayed by the learner, the other half is
             only ever seen by the guardian (audit).
  lesson   : an operator labels 5 windows per class (20), from 1730/1750 rpm, including the new ball fault.
  test 1   : every window at 1772 and 1797 rpm (speeds never used for training), 48 kHz.
  test 2   : the 12 kHz drive-end channel at 1772/1797 rpm: a different acquisition system, plus a 28-mil fault
             size that exists nowhere else. Nothing is tuned on it.
Prints JSON with v1 and v2 on both tests, the guardian's verdict and a 5-fold estimate of what the guardian
can measure on the device (lesson cases held out).
"""
import argparse
import ctypes as C
import json

import numpy as np

import pl


def split(seed=0, k=5, mem_per_class=40):
    t = pl.feature_table()
    F, y, rpm, fs = t["F"], t["y"], t["rpm"], t["fs"]
    rng = np.random.default_rng(seed)
    pool = np.where(np.isin(rpm, (1730, 1750)) & (fs == 48000))[0]
    dev = np.sort(np.random.default_rng(1000 + seed).choice(pool, len(pool) * 3 // 10, replace=False))
    train_pool = np.setdiff1d(pool, dev)
    lesson = np.concatenate([rng.choice(train_pool[y[train_pool] == c], k, replace=False) for c in range(4)])
    rest = np.setdiff1d(train_pool, lesson)
    factory = rest[y[rest] != 2]
    mem = []
    for c in (0, 1, 3):
        idx = factory[y[factory] == c]
        mem.append(rng.choice(idx, min(mem_per_class, len(idx)), replace=False))
    mem = np.concatenate(mem)
    rng.shuffle(mem)
    replay, audit = mem[: len(mem) // 2], mem[len(mem) // 2:]
    test1 = np.where(np.isin(rpm, (1772, 1797)) & (fs == 48000))[0]
    test2 = np.where(np.isin(rpm, (1772, 1797)) & (fs == 12000))[0]
    return t, dict(dev=dev, factory=factory, lesson=lesson, replay=replay, audit=audit, test1=test1, test2=test2)


def factory_model(t, idx, seed=0):
    rng = np.random.default_rng(seed + 7)
    idx = np.concatenate([rng.choice(idx[t["y"][idx] == c], min(85, int((t["y"][idx] == c).sum())), replace=False)
                          for c in (0, 1, 3)])
    F, y = t["F"][idx], t["y"][idx]
    m0 = pl.init_model(t["F"][idx], seed)
    cfg = pl.lib.pl_learn_default()
    cfg.iterations, cfg.l2_anchor, cfg.seed = 600, 0.0, seed + 1
    m = pl.learn(m0, (F[:0], y[:0]), (F, y), cfg=cfg, gen=0)
    m.class_mask = 0b1011
    m.generation = 0
    pl.lib.pl_model_seal(C.byref(m))
    return m


def guard(active, cand, t, mem_idx, hold_idx, cv=None):
    g = pl.lib.pl_guard_default()
    mc, mn = pl.cases(t["F"][mem_idx], t["y"][mem_idx])
    hc, hn = pl.cases(t["F"][hold_idx], t["y"][hold_idx])
    r = pl.GuardReport()
    cvp = (C.c_float * 4)(*cv) if cv is not None else None
    pl.lib.pl_guard_check(C.byref(g), C.byref(active), C.byref(cand), mc, mn, hc, hn, cvp, C.byref(r))
    return pl.VERDICTS[r.verdict], r.reason.decode()


def run(seed=0, cfg_over=None):
    t, s = split(seed)
    F, y = t["F"], t["y"]
    v1 = factory_model(t, s["factory"], seed)
    cfg = pl.lib.pl_learn_default()
    for k, v in (cfg_over or {}).items():
        setattr(cfg, k, v)
    lesson, replay = s["lesson"], s["replay"]
    v2 = pl.learn(v1, (F[lesson], y[lesson]), (F[replay], y[replay]), cfg=cfg, gen=1)
    # what the guardian can know on the device: 5-fold, one lesson case per class held out per fold
    folds = []
    per = {c: lesson[y[lesson] == c] for c in range(4)}
    for f in range(5):
        hold = np.array([per[c][f] for c in range(4)])
        tr = np.setdiff1d(lesson, hold)
        vf = pl.learn(v1, (F[tr], y[tr]), (F[replay], y[replay]), cfg=cfg, gen=1)
        folds.append(pl.predict(vf, F[hold]) == y[hold])
    cv = np.array(folds)
    verdict = guard(v1, v2, t, s["audit"], lesson, [float(cv[:, c].mean()) for c in range(4)])
    out = {
        "seed": seed, "cfg": {k: getattr(cfg, k) for k, _ in pl.LearnCfg._fields_},
        "v1": {"test1": pl.report(v1, F[s["test1"]], y[s["test1"]]), "test2": pl.report(v1, F[s["test2"]], y[s["test2"]])},
        "v2": {"test1": pl.report(v2, F[s["test1"]], y[s["test1"]]), "test2": pl.report(v2, F[s["test2"]], y[s["test2"]])},
        "guardian": verdict,
        "cv_on_device": {pl.CLASSES[c]: float(cv[:, c].mean()) for c in range(4)},
        "sizes": {k: int(len(v)) for k, v in s.items()},
    }
    sz = t["size"][s["test2"]]
    p = pl.predict(v2, F[s["test2"]])
    out["v2"]["test2_by_size"] = {int(z): round(100 * float(np.mean(p[sz == z] == y[s["test2"]][sz == z])), 1)
                                  for z in np.unique(sz)}
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--seeds", type=int, default=1)
    a = ap.parse_args()
    res = [run(s) for s in range(a.seeds)]
    print(json.dumps(res if a.seeds > 1 else res[0], indent=1))
