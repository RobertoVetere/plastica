"""Tiny client for Plastica's TCP telemetry: prints a summary and sends commands.
usage: python3 tools/plctl.py [--host H] [--port P] [--cmd "teach"] [--watch SECONDS] [--json]"""
import argparse, json, socket, sys, time

def connect(host, port):
    s = socket.create_connection((host, port), timeout=10)
    f = s.makefile("rwb")
    return s, f

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1"); ap.add_argument("--port", type=int, default=7777)
    ap.add_argument("--cmd", action="append", default=[]); ap.add_argument("--watch", type=float, default=2)
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    s, f = connect(a.host, a.port)
    for c in a.cmd:
        s.sendall((c + "\n").encode())
    t0 = time.time(); last = None; recs = []; evs = []
    while time.time() - t0 < a.watch:
        line = f.readline()
        if not line: break
        last = json.loads(line); recs += last["recs"]; evs += last["events"]
    if a.json:
        print(json.dumps({"last": last, "recs": recs, "events": evs})); return
    L = last
    names = ["normal", "inner", "ball", "outer"]
    print(f"t={L['t']:.1f}s active gen {L['active']['gen']} mask {L['active']['mask']} shadow {L['shadow']} rpm {L['rpm']}")
    for k in ("ctl", "sensor", "infer"):
        x = L[k]; print(f"  {k:6s} n={x['n']} miss={x['miss']} last={x['last_us']}us max={x['max_us']}us maxlate={x['max_late_us']}us p99late={x['p99_late_us']}us")
    print("  learn", L["learn"])
    for r in recs[-8:]:
        print(f"  win {r['seq']} truth={names[r['truth']]:6s} pred={names[r['pred']]:6s} shadow={names[r['ps']] if r['ps']>=0 else '-':6s} {r['us']}us rpm={r['rpm']}")
    for e in evs[-12:]:
        print(f"  [{e['t']:.1f}] {e['x']}")

main()
