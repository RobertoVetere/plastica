"""Same learner and guardian, different machine: a body-worn sensor (UCI HAR, smartphone IMU on the waist).

Only the front end changes (16 standard UCI HAR features instead of the bearing physics). The learner, the
guardian and the lesson protocol are the C core used on QNX, unchanged.

Scenario: a wearable care monitor knows sitting, walking and standing (model v1, trained on the official training
subjects). A carer teaches a new state, lying down (what a fall detector needs to recognise afterwards), with
5 labelled windows per class (20) from training subjects. Test: the official test subjects (people never seen).
Five draws.
"""
import ctypes as C
import json
import os
import re

import numpy as np

import eval_offline as E
import pl

HAR = os.path.join(pl.DATA, "HumanActivityRecognition")
# tBodyAcc mean/std xyz, tGravityAcc mean xyz, tBodyAccMag mean, tBodyGyro std xyz, tBodyAccJerkMag mean,
# tBodyGyroMag mean, fBodyAccMag mean
COLS = [0, 1, 2, 3, 4, 5, 40, 41, 42, 200, 123, 124, 125, 226, 239, 502]
MAP = {4: 0, 1: 1, 6: 2, 5: 3}  # sitting (nominal), walking, standing are known; lying (6) is new -> slot 2
NAMES = ["sitting", "walking", "lying (new)", "standing"]


def har_reason(text):
    """The C guardian names classes after the bearing domain; give them their activity names here."""
    plain = [n.replace(" (new)", "") for n in NAMES]
    return re.sub(r"\b(%s)\b" % "|".join(pl.CLASSES), lambda m: plain[pl.CLASSES.index(m.group(1))], text)


def load(split):
    X = np.loadtxt(os.path.join(HAR, f"X_{split}.txt"))[:, COLS].astype(np.float32)
    y = np.loadtxt(os.path.join(HAR, f"y_{split}.txt")).astype(int)
    keep = np.isin(y, list(MAP))
    return X[keep], np.array([MAP[v] for v in y[keep]])


def run(seed):
    Xtr, ytr = load("train")
    Xte, yte = load("test")
    rng = np.random.default_rng(seed)
    lesson = np.concatenate([rng.choice(np.where(ytr == c)[0], 5, replace=False) for c in range(4)])
    rest = np.setdiff1d(np.arange(len(ytr)), lesson)
    known = rest[ytr[rest] != 2]
    fac = np.concatenate([rng.choice(known[ytr[known] == c], 85, replace=False) for c in (0, 1, 3)])
    mem = np.concatenate([rng.choice(np.setdiff1d(known[ytr[known] == c], fac), 40, replace=False) for c in (0, 1, 3)])
    rng.shuffle(mem)
    rep, aud = mem[:60], mem[60:]
    m0 = pl.init_model(Xtr[fac], seed)
    cfg = pl.lib.pl_learn_default(); cfg.iterations, cfg.seed = 600, seed + 1
    v1 = pl.learn(m0, (Xtr[:0], ytr[:0]), (Xtr[fac], ytr[fac]), cfg=cfg, gen=0)
    v1.class_mask = 0b1011
    pl.lib.pl_model_seal(C.byref(v1))
    v2 = pl.learn(v1, (Xtr[lesson], ytr[lesson]), (Xtr[rep], ytr[rep]), gen=1)
    per = {c: lesson[ytr[lesson] == c] for c in range(4)}
    folds = []
    for f in range(5):
        hold = np.array([per[c][f] for c in range(4)])
        tr = np.setdiff1d(lesson, hold)
        vf = pl.learn(v1, (Xtr[tr], ytr[tr]), (Xtr[rep], ytr[rep]), gen=1)
        folds.append(pl.predict(vf, Xtr[hold]) == ytr[hold])
    cv = np.array(folds).mean(0)
    mc, mn = pl.cases(Xtr[aud], ytr[aud]); hc, hn = pl.cases(Xtr[lesson], ytr[lesson]); r = pl.GuardReport()
    g = pl.lib.pl_guard_default()
    g.health_check = 0  # activities, not machine health: the rest of the guardian is unchanged
    pl.lib.pl_guard_check(C.byref(g), C.byref(v1), C.byref(v2), mc, mn, hc, hn,
                          (C.c_float * 4)(*map(float, cv)), C.byref(r))
    rep1, rep2 = pl.report(v1, Xte, yte), pl.report(v2, Xte, yte)
    rename = lambda d: {NAMES[pl.CLASSES.index(k)]: v for k, v in d["recall"].items()}
    return {"seed": seed, "v1": {"balanced_acc": rep1["balanced_acc"], "recall": rename(rep1)},
            "v2": {"balanced_acc": rep2["balanced_acc"], "recall": rename(rep2)},
            "guardian": [pl.VERDICTS[r.verdict], har_reason(r.reason.decode())], "test_windows": int(len(yte))}


if __name__ == "__main__":
    res = [run(s) for s in range(5)]
    with open(os.path.join(pl.ROOT, "docs", "results_har.json"), "w") as f:
        json.dump(res, f, indent=1)
    for k in ("v1", "v2"):
        print(k, "balanced %.1f" % np.mean([x[k]["balanced_acc"] for x in res]),
              "lying %.1f" % np.mean([x[k]["recall"]["lying (new)"] for x in res]), "standing %.1f" % np.mean([x[k]["recall"]["standing"] for x in res]))
    print([x["guardian"][0] for x in res])
