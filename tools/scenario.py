"""Runs the full Plastica story against a live QNX target and records what happened, phase by phase.

Phases: baseline -> honest lesson -> poisoned lesson -> mislabelled lesson -> corrupted candidate ->
runaway learner -> inferd killed -> noisy neighbour -> rollback -> re-teach.
For every phase it stores the control-loop, sensor and inference timing seen during that phase, the live
detection of ball faults by the active model, and the events the device logged.

usage: python3 tools/scenario.py [--host H] [--port P] [--out sessions/run.json] [--fast]
"""
import argparse
import json
import os
import socket
import time

NAMES = ["normal", "inner_race", "ball", "outer_race"]


class Link:
    def __init__(self, host, port, record=None):
        self.s = socket.create_connection((host, port), timeout=15)
        self.f = self.s.makefile("rb")
        self.recs, self.events, self.last = [], [], None
        self.rec = open(record, "w") if record else None

    def send(self, cmd):
        self.s.sendall((cmd + "\n").encode())

    def pump(self, seconds):
        t0 = time.time()
        while time.time() - t0 < seconds:
            line = self.f.readline()
            if not line:
                raise RuntimeError("telemetry closed")
            self.last = json.loads(line)
            if self.rec:
                self.rec.write(line.decode().rstrip("\n") + "\n")
            self.recs += self.last["recs"]
            self.events += self.last["events"]
        return self.last

    def wait_learn(self, before, timeout=120):
        """until the lesson ends (promoted or rejected): the device bumps learn.id"""
        t0 = time.time()
        while time.time() - t0 < timeout:
            L = self.pump(0.3)["learn"]
            if L["id"] != before:
                return L
        return self.last["learn"]


def snap(link):
    L = link.last
    return {k: dict(L[k]) for k in ("ctl", "sensor", "infer")}


def delta(a, b):
    """timing during a phase: count and misses are differences; maxima are since boot, so we keep both"""
    out = {}
    for k in a:
        out[k] = {"ticks": b[k]["n"] - a[k]["n"], "misses": b[k]["miss"] - a[k]["miss"],
                  "max_late_us_since_boot": b[k]["max_late_us"], "p99_late_us": b[k]["p99_late_us"],
                  "last_exec_us": b[k]["last_us"], "max_exec_us_since_boot": b[k]["max_us"]}
    return out


def detection(recs):
    ball = [r for r in recs if r["truth"] == 2]
    healthy = [r for r in recs if r["truth"] == 0]
    known = [r for r in recs if r["truth"] in (1, 3)]
    return {"windows": len(recs),
            "ball_detected": f"{sum(r['pred'] == 2 for r in ball)}/{len(ball)}",
            "false_alarms": f"{sum(r['pred'] != 0 for r in healthy)}/{len(healthy)}",
            "inner_outer_correct": f"{sum(r['pred'] == r['truth'] for r in known)}/{len(known)}",
            "infer_us_mean": round(sum(r["us"] for r in recs) / max(1, len(recs)))}


def phase(link, name, action, watch, log):
    a = snap(link)
    r0, e0 = len(link.recs), len(link.events)
    t0 = link.last["t"]
    learn = action() if action else None
    if watch:
        link.pump(watch)
    b = snap(link)
    p = {"phase": name, "t_start": t0, "t_end": link.last["t"], "timing": delta(a, b),
         "detection": detection(link.recs[r0:]), "events": [e["x"] for e in link.events[e0:]],
         "active_gen": link.last["active"]["gen"]}
    if learn:
        p["learn"] = learn
    log.append(p)
    print(f"== {name}: gen {p['active_gen']}  ctl misses {p['timing']['ctl']['misses']}/{p['timing']['ctl']['ticks']}  "
          f"ball {p['detection']['ball_detected']}  FA {p['detection']['false_alarms']}")
    for e in p["events"]:
        print("   ", e)
    return p


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=7777)
    ap.add_argument("--out", default="sessions/run.json")
    ap.add_argument("--fast", action="store_true")
    ap.add_argument("--record", default=None, help="also save every telemetry line (dashboard replay)")
    a = ap.parse_args()
    w = 20 if a.fast else 45
    link = Link(a.host, a.port, a.record)
    link.pump(2)
    log = []

    def teach(kind):
        def go():
            before = link.last["learn"]["id"]
            link.send(f"teach {kind}")
            return link.wait_learn(before)
        return go

    phase(link, "baseline (factory model, never saw a ball fault)", None, w, log)
    phase(link, "honest lesson: 20 labelled windows incl. ball", teach("honest"), 2, log)
    phase(link, "after promotion", None, w, log)
    phase(link, "attack: poisoned lesson (healthy labelled ball)", teach("poison"), 2, log)
    phase(link, "attack: mislabelled lesson (inner race labelled outer race)", teach("mislabel"), 2, log)
    phase(link, "attack: corrupted candidate (bit flips after sealing)", teach("corrupt"), 2, log)
    phase(link, "attack: runaway learner (never answers, burns CPU)", teach("runaway"), 4, log)
    phase(link, "attack: inference process killed", lambda: link.send("kill inferd"), 10, log)
    phase(link, "attack: noisy neighbour on every CPU", lambda: link.send("hog on"), w, log)
    link.send("hog off")
    phase(link, "rollback to the previous model", lambda: link.send("rollback"), w // 2, log)
    phase(link, "re-teach", teach("honest"), w // 2, log)
    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    with open(a.out, "w") as f:
        json.dump({"phases": log, "final": link.last}, f, indent=1)
    print("saved", a.out)


if __name__ == "__main__":
    main()
