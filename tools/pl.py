"""ctypes binding of the Plastica core (same C code that runs on QNX) plus CWRU data loading.

Used by the offline evaluation and by the tools that build the factory model and the demo data.
"""
import ctypes as C
import glob
import os

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB = os.environ.get("PLASTICA_LIB", os.path.join(ROOT, "build", "libplastica.so"))
DATA = os.environ.get("PLASTICA_DATA", os.path.join(ROOT, "data"))
CWRU = os.path.join(DATA, "CWRU_Bearing_NumPy", "Data")

NC, NF, NMAX = 4, 16, 16384
CLASSES = ["normal", "inner_race", "ball", "outer_race"]
CODE = {"Normal": 0, "IR": 1, "B": 2, "OR": 3}
NP = NC * NF + NC
MAX_TEACH, MAX_REPLAY = 64, 256
PK_LIVE, PK_LESSON = 0, 1


class Orders(C.Structure):
    _fields_ = [("bpfo", C.c_float), ("bpfi", C.c_float), ("bsf", C.c_float), ("ftf", C.c_float)]


class Bearing(C.Structure):
    _fields_ = [("n_balls", C.c_int), ("ball_d", C.c_float), ("pitch_d", C.c_float), ("contact", C.c_float)]


class Model(C.Structure):
    _fields_ = [("magic", C.c_uint32), ("size", C.c_uint32), ("generation", C.c_uint64), ("parent", C.c_uint64),
                ("class_mask", C.c_uint32), ("reserved", C.c_uint32),
                ("mu", C.c_float * NF), ("inv_sd", C.c_float * NF),
                ("w", (C.c_float * NF) * NC), ("b", C.c_float * NC), ("crc", C.c_uint32)]


class Case(C.Structure):
    _fields_ = [("f", C.c_float * NF), ("label", C.c_uint8), ("origin", C.c_uint8), ("tag", C.c_uint16)]


class Eval(C.Structure):
    _fields_ = [("n", C.c_int), ("confusion", (C.c_int * NC) * NC), ("recall", C.c_float * NC),
                ("balanced_acc", C.c_float), ("false_alarms", C.c_int), ("healthy", C.c_int),
                ("missed", C.c_int), ("faulty", C.c_int)]


class LearnCfg(C.Structure):
    _fields_ = [("iterations", C.c_int), ("lr", C.c_float), ("l2", C.c_float), ("l2_anchor", C.c_float), ("anchor_known", C.c_float),
                ("replay_weight", C.c_float), ("seed", C.c_uint32)]


class Learner(C.Structure):
    _fields_ = [("cfg", LearnCfg), ("parent", Model), ("cand", Model),
                ("cases", Case * (MAX_TEACH + MAX_REPLAY)), ("weight", C.c_float * (MAX_TEACH + MAX_REPLAY)),
                ("n", C.c_int), ("step", C.c_int), ("rng", C.c_uint32), ("loss", C.c_float),
                ("m1", C.c_float * NP), ("v1", C.c_float * NP)]


class GuardCfg(C.Structure):
    _fields_ = [("min_new_recall", C.c_float), ("max_old_drop", C.c_float), ("max_false_alarms", C.c_int),
                ("min_balanced_acc", C.c_float), ("health_check", C.c_int)]


class GuardReport(C.Structure):
    _fields_ = [("verdict", C.c_int), ("old_on_memory", Eval), ("cand_on_memory", Eval),
                ("cand_on_holdout", Eval), ("new_classes", C.c_uint32), ("reason", C.c_char * 160)]


class Scratch(C.Structure):
    _fields_ = [("re", C.c_float * NMAX), ("im", C.c_float * NMAX), ("er", C.c_float * NMAX),
                ("ei", C.c_float * NMAX), ("tw_re", C.c_float * (NMAX // 2)), ("tw_im", C.c_float * (NMAX // 2)),
                ("tw_n", C.c_int)]


lib = C.CDLL(LIB)
lib.pl_fault_orders.restype = Orders
lib.pl_fault_orders.argtypes = [C.POINTER(Bearing)]
lib.pl_features.argtypes = [C.POINTER(C.c_float), C.c_int, C.c_float, C.c_float, C.POINTER(Orders),
                            C.POINTER(Scratch), C.POINTER(C.c_float)]
lib.pl_infer.argtypes = [C.POINTER(Model), C.POINTER(C.c_float), C.POINTER(C.c_float)]
lib.pl_learn_default.restype = LearnCfg
lib.pl_guard_default.restype = GuardCfg
lib.pl_learn_begin.argtypes = [C.POINTER(Learner), C.POINTER(Model), C.POINTER(Case), C.c_int,
                               C.POINTER(Case), C.c_int, C.POINTER(LearnCfg)]
lib.pl_learn_run.argtypes = [C.POINTER(Learner), C.c_int]
lib.pl_learn_finish.argtypes = [C.POINTER(Learner), C.c_uint64, C.POINTER(Model)]
lib.pl_model_seal.argtypes = [C.POINTER(Model)]
lib.pl_model_check.argtypes = [C.POINTER(Model)]
lib.pl_evaluate.argtypes = [C.POINTER(Model), C.POINTER(Case), C.c_int, C.POINTER(Eval)]
lib.pl_guard_check.argtypes = [C.POINTER(GuardCfg), C.POINTER(Model), C.POINTER(Model), C.POINTER(Case), C.c_int,
                               C.POINTER(Case), C.c_int, C.POINTER(C.c_float), C.POINTER(GuardReport)]
VERDICTS = ["accept", "corrupt", "forgets", "false_alarms", "did_not_learn", "inconsistent"]

SKF6205 = Bearing(9, 0.3126, 1.537, 0.0)
ORDERS = lib.pl_fault_orders(C.byref(SKF6205))
_scratch = Scratch()


def features(x, fs, rpm):
    x = np.ascontiguousarray(x, dtype=np.float32)
    out = (C.c_float * NF)()
    r = lib.pl_features(x.ctypes.data_as(C.POINTER(C.c_float)), len(x), fs, rpm / 60.0, C.byref(ORDERS),
                        C.byref(_scratch), out)
    assert r == 0
    return np.array(out[:], dtype=np.float32)


# ---------------------------------------------------------------- data

def recordings(fs48=True):
    """Yields (file, class code, rpm, fault size mils, fs, signal)."""
    pats = ["*/*_DE48.npz", "*/*_Normal.npz"] if fs48 else ["*/*_DE12.npz"]
    for pat in pats:
        for f in sorted(glob.glob(os.path.join(CWRU, pat))):
            b = os.path.basename(f)
            rpm = int(b.split("_")[0])
            if "Normal" in b:
                c, size = 0, 0
            else:
                c, size = CODE[b.split("_")[1].split("@")[0]], int(b.split("_")[2])
            yield b, c, rpm, size, (48000 if fs48 else 12000), np.load(f)["DE"].ravel().astype(np.float32)


def windows(sig, n):
    k = len(sig) // n
    return [sig[i * n:(i + 1) * n] for i in range(k)]


def feature_table(cache=os.path.join(ROOT, "build", "features.npz")):
    """All windows of both acquisition systems, as features. 48 kHz: 16384 samples, 12 kHz: 4096 samples
    (both 0.34 s). Normal at 12 kHz does not exist in CWRU: it is made by decimating the 48 kHz normal
    recordings with an anti-alias filter (scipy.signal.decimate), as the 12 kHz channel itself would."""
    if os.path.exists(cache):
        d = np.load(cache, allow_pickle=True)
        return {k: d[k] for k in d.files}
    from scipy.signal import decimate
    rows = {k: [] for k in ["F", "y", "rpm", "size", "fs", "fname"]}

    def add(b, c, rpm, size, fs, sig, n):
        for w in windows(sig, n):
            rows["F"].append(features(w, fs, rpm)); rows["y"].append(c); rows["rpm"].append(rpm)
            rows["size"].append(size); rows["fs"].append(fs); rows["fname"].append(b)

    for b, c, rpm, size, fs, sig in recordings(True):
        add(b, c, rpm, size, fs, sig, 16384)
        if c == 0 and rpm in (1772, 1797):
            add(b.replace(".npz", "_dec12.npz"), c, rpm, size, 12000, decimate(sig, 4).astype(np.float32), 4096)
    for b, c, rpm, size, fs, sig in recordings(False):
        add(b, c, rpm, size, fs, sig, 4096)
    t = {k: np.array(v) for k, v in rows.items()}
    np.savez(cache, **t)
    return t


# ---------------------------------------------------------------- helpers around the C API

def cases(F, y, origin=0):
    arr = (Case * max(1, len(y)))()
    for i, (f, l) in enumerate(zip(F, y)):
        arr[i].f[:] = list(map(float, f)); arr[i].label = int(l); arr[i].origin = origin; arr[i].tag = i
    return arr, len(y)


def init_model(F, seed=0):
    m = Model()
    mu, sd = F.mean(0), F.std(0) + 1e-6
    m.mu[:] = list(map(float, mu)); m.inv_sd[:] = list(map(float, 1 / sd))
    lib.pl_model_seal(C.byref(m))
    return m


def learn(parent, teach, replay=(None, None), cfg=None, gen=1):
    L = Learner()
    tc, tn = cases(*teach, origin=1) if len(teach[1]) else ((Case * 1)(), 0)
    if replay[0] is not None and len(replay[1]):
        rc, rn = cases(*replay)
    else:
        rc, rn = (Case * 1)(), 0
    cfg = cfg or lib.pl_learn_default()
    assert lib.pl_learn_begin(C.byref(L), C.byref(parent), tc, tn, rc, rn, C.byref(cfg)) == 0
    while not lib.pl_learn_run(C.byref(L), 50):
        pass
    out = Model()
    lib.pl_learn_finish(C.byref(L), gen, C.byref(out))
    return out


def predict(m, F):
    out = np.zeros(len(F), int)
    for i, f in enumerate(F):
        out[i] = lib.pl_infer(C.byref(m), (C.c_float * NF)(*map(float, f)), None)
    return out


def bal_acc(y, p):
    return float(np.mean([np.mean(p[y == c] == c) for c in range(NC) if np.any(y == c)]))


def report(m, F, y):
    p = predict(m, F)
    return {"balanced_acc": round(100 * bal_acc(y, p), 1),
            "recall": {CLASSES[c]: round(100 * float(np.mean(p[y == c] == c)), 1) for c in range(NC) if np.any(y == c)},
            "false_alarms": f"{int(((p > 0) & (y == 0)).sum())}/{int((y == 0).sum())}"}


def model_bytes(m):
    return bytes(m)
