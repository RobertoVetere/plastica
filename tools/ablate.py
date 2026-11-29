import numpy as np, pl, dev_shift as D, eval_offline as E, sys, io, contextlib
t0 = pl.feature_table()
orig = pl.feature_table
def with_mask(keep):
    t = dict(t0); F = t0["F"].copy(); F[:, [i for i in range(pl.NF) if i not in keep]] = 0.0; t["F"] = F
    pl.feature_table = lambda: t
    out = [D.run(a, b, s) for (a, b) in ((1730, 1750), (1750, 1730)) for s in range(5)]
    pl.feature_table = orig
    return np.mean([o[0] for o in out]), np.mean([o[1] for o in out]), sum(o[3]=="accept" for o in out)
names = ["rms","kurt","crest","ir","ball","or","irL","ballL","orL","e01","e13","e35","envpk","1x","cage","irsb"]
full = list(range(pl.NF))
print("full", with_mask(full))
for i in full:
    print("-", names[i], with_mask([j for j in full if j != i]))
