import numpy as np, pl, dev_shift as D
t0 = pl.feature_table(); orig = pl.feature_table
def with_mask(keep):
    t = dict(t0); F = t0["F"].copy(); F[:, [i for i in range(pl.NF) if i not in keep]] = 0.0; t["F"] = F
    pl.feature_table = lambda: t
    out = [D.run(a, b, s) for (a, b) in ((1730, 1750), (1750, 1730)) for s in range(5)]
    pl.feature_table = orig
    return round(np.mean([o[0] for o in out]),1), round(np.mean([o[1] for o in out]),1), sum(o[3]=="accept" for o in out), sum(int(o[2].split('/')[0]) for o in out)
sets = {
 "phys16": list(range(16)),
 "core6": [0,1,2,3,4,5],
 "core9": [0,1,2,3,4,5,6,7,8],
 "lvl+scores+cage": [0,1,2,3,4,5,14],
 "rms+scores": [0,3,4,5],
 "phys_no_energy": [0,1,2,3,4,5,6,7,8,12,13,14,15],
 "ord_only": list(range(16,80)),
 "rms+ord": [0]+list(range(16,80)),
}
for k,v in sets.items(): print(k, with_mask(v))
