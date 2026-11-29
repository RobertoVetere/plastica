"""Builds what the device ships with, from the public CWRU recordings and the same C core:

  factory.model  - model v1 trained by the "machine maker" on normal / inner race / outer race (no ball)
  memory.cases   - trusted factory cases kept on the device; tag bit 15 set = audit half (guardian only)
  stream.pack    - real vibration windows the machine replays live (1772 and 1797 rpm: speeds never trained on)
                   plus the 20 lesson windows the operator labels (1730 and 1750 rpm)

Everything comes from tools/eval_offline.split(seed), the same split as the offline evaluation.
usage: python3 tools/make_assets.py [outdir] [seed]
"""
import ctypes as C
import os
import struct
import sys

import numpy as np

import eval_offline as E
import pl

LIVE_PER_CLASS = 24


def main(out, seed=0):
    os.makedirs(out, exist_ok=True)
    t, s = E.split(seed)
    F, y = t["F"], t["y"]
    v1 = E.factory_model(t, s["factory"], seed)
    with open(os.path.join(out, "factory.model"), "wb") as f:
        f.write(bytes(v1))
    rc, rn = pl.cases(F[s["replay"]], y[s["replay"]])
    ac, an = pl.cases(F[s["audit"]], y[s["audit"]])
    for i in range(an):
        ac[i].tag = 0x8000 | i
    with open(os.path.join(out, "memory.cases"), "wb") as f:
        f.write(bytes(rc)[: rn * C.sizeof(pl.Case)])
        f.write(bytes(ac)[: an * C.sizeof(pl.Case)])

    # raw windows: re-read the recordings in the same order as feature_table()
    rng = np.random.default_rng(seed + 99)
    live = np.concatenate([rng.choice(s["test1"][y[s["test1"]] == c], LIVE_PER_CLASS, replace=False) for c in range(4)])
    lesson = s["lesson"]
    wanted = {int(i): (pl.PK_LESSON if i in set(lesson.tolist()) else pl.PK_LIVE) for i in np.concatenate([live, lesson])}
    raw = {}
    k = 0
    for b, c, rpm, size, fs, sig in pl.recordings(True):
        for w in pl.windows(sig, 16384):
            if k in wanted:
                raw[k] = (c, rpm, size, fs, w)
            k += 1
        if c == 0 and rpm in (1772, 1797):
            from scipy.signal import decimate
            k += len(pl.windows(decimate(sig, 4), 4096))
    order = sorted(raw)
    idx, data, off = [], [], 0
    for i in order:
        c, rpm, size, fs, w = raw[i]
        assert np.allclose(pl.features(w, fs, rpm), F[i], atol=1e-4), "window/feature mismatch"
        idx.append(struct.pack("<BBBBHHIII", c, wanted[i], size, 0, rpm, 0, fs, len(w), off))
        data.append(np.asarray(w, dtype="<f4").tobytes())
        off += len(w)
    with open(os.path.join(out, "stream.pack"), "wb") as f:
        f.write(struct.pack("<IIII", 0x4B504C50, 1, len(order), 0))
        f.write(b"".join(idx))
        f.write(b"".join(data))
    print(f"assets in {out}: factory gen 0, memory {rn} replay + {an} audit, "
          f"{sum(v == pl.PK_LIVE for v in wanted.values())} live + {len(lesson)} lesson windows")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(pl.ROOT, "build", "assets"),
         int(sys.argv[2]) if len(sys.argv) > 2 else 0)
