"""Speed-shift development check, on the training speeds only: factory+lesson at one of 1730/1750 rpm,
evaluate at the other. Used to design the front end without touching 1772/1797 rpm or the 12 kHz data."""
import sys, numpy as np, pl, eval_offline as E
def run(tr, te, seed):
    t = pl.feature_table(); F, y, rpm, fs = t["F"], t["y"], t["rpm"], t["fs"]
    rng = np.random.default_rng(seed)
    pool = np.where((rpm == tr) & (fs == 48000))[0]
    lesson = np.concatenate([rng.choice(pool[y[pool] == c], 5, replace=False) for c in range(4)])
    rest = np.setdiff1d(pool, lesson); fac = rest[y[rest] != 2]
    mem = np.concatenate([rng.choice(fac[y[fac] == c], min(40, (y[fac] == c).sum()), replace=False) for c in (0, 1, 3)])
    rng.shuffle(mem); rep, aud = mem[:len(mem)//2], mem[len(mem)//2:]
    v1 = E.factory_model(t, fac, seed)
    import os, json
    cfg = pl.lib.pl_learn_default()
    for k, v in json.loads(os.environ.get("CFG", "{}")).items(): setattr(cfg, k, v)
    v2 = pl.learn(v1, (F[lesson], y[lesson]), (F[rep], y[rep]), cfg=cfg, gen=1)
    test = np.where((rpm == te) & (fs == 48000))[0]
    r = pl.report(v2, F[test], y[test]); g = E.guard(v1, v2, t, aud, lesson)
    return r["balanced_acc"], r["recall"]["ball"], r["false_alarms"], g[0]
if __name__ == "__main__":
  out = [run(a, b, s) for (a, b) in ((1730, 1750), (1750, 1730)) for s in range(5)]
  print("bal %.1f  ball %.1f  accepted %d/10" % (np.mean([o[0] for o in out]), np.mean([o[1] for o in out]), sum(o[3] == "accept" for o in out)), [o[2] for o in out])
