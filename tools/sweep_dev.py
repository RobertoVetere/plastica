"""Development sweep: tunes front end and learner on DEV data only (1730/1750 rpm windows that are neither
in the lesson nor in the device memory). Test sets are not touched here."""
import itertools, json, sys
import numpy as np
import pl, eval_offline as E

def dev_run(seed, cfg_over):
    t, s = E.split(seed)
    F, y = t["F"], t["y"]
    dev = s["dev"]
    v1 = E.factory_model(t, s["factory"], seed)
    cfg = pl.lib.pl_learn_default()
    for k, v in cfg_over.items(): setattr(cfg, k, v)
    v2 = pl.learn(v1, (F[s["lesson"]], y[s["lesson"]]), (F[s["replay"]], y[s["replay"]]), cfg=cfg, gen=1)
    ver = E.guard(v1, v2, t, s["audit"], s["lesson"])
    r = pl.report(v2, F[dev], y[dev])
    return r["balanced_acc"], r["recall"].get("ball", 0), r["false_alarms"], ver[0]

import os
grid = json.loads(os.environ.get('GRID', '{"iterations":[300],"lr":[0.02],"l2_anchor":[0.0],"replay_weight":[1.0]}'))
keys = list(grid)
res = []
for vals in itertools.product(*[grid[k] for k in keys]):
    over = dict(zip(keys, vals))
    runs = [dev_run(s, over) for s in range(5)]
    ba = np.mean([r[0] for r in runs]); ball = np.mean([r[1] for r in runs])
    acc = sum(r[3] == "accept" for r in runs)
    res.append((ba, ball, acc, over, [r[2] for r in runs], [r[3] for r in runs]))
res.sort(key=lambda r: (-r[2], -r[0]))
for r in res[:12]: print(round(r[0],1), round(r[1],1), r[2], r[3], r[4], r[5])
