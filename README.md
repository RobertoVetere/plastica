# Plastica

**A machine that learns a new fault from 20 labelled examples, on its own controller, while it keeps working,
and that can never be made worse by what it learns. Built on QNX OS 8.0.**

![Plastica dashboard: live from QNX](docs/img/dashboard.png)

**Live dashboard (replay of a QNX session):** [plastica-iota.vercel.app](https://plastica-iota.vercel.app/) · **Demo video:** [`media/plastica-demo.mp4`](media/plastica-demo.mp4)

## Where to check

Every claim, where it appears in the [demo video](media/plastica-demo.mp4) and where to verify it in this repository.

| Claim | Video | Repository |
|---|---|---|
| The factory model cannot see ball faults (0 %) | 0:00–0:20 | [Results](#results); `sessions/demo_tcg.jsonl` |
| A 20-window lesson, learned on the device by a sandboxed process | 0:22–0:36 | `qnx/learnd.c`: `sporadic()` (`SCHED_SPORADIC` budget), `lock_down()` (`procmgr_ability()` deny + lock, runs as `qnxuser`) |
| The guardian audits on memory the learner never saw, then runs the candidate in shadow | 0:38–0:55 | `qnx/guardiand.c` (`learn_job()`), `core/guard.c` |
| Promotion is atomic, between two windows; rollback is one click | 0:57–1:08 | `qnx/inferd.c` (one model slot read per window) |
| The learner only gets the CPU the control loop leaves free | 1:11–1:19 | `qnx/learnd.c` `sporadic()`; `qnx/plantd.c` (1 kHz loop on timer pulses) |
| Poisoned, mislabelled and corrupted lessons refused; runaway learner killed at its deadline | 1:23–1:44 | [attack table](#results); `core/guard.c`; `qnx/guardiand.c` `watchdog_thread()`; `tools/scenario.py`; `sessions/` |
| Diagnosis killed: back in milliseconds; noisy neighbour on every CPU | 1:45–1:58 | `qnx/superd.c` (supervisor, shared model store); `sessions/` |
| Ball faults 0 % → 74.6 % on public data at unseen speeds; a wearable learns "lying" 0 % → 98.7 % | 1:58–2:15 | `tools/eval_offline.py`, `docs/results_offline.json`, `docs/PROTOCOL.md`; `tools/eval_har.py`, `docs/results_har.json` |
| Runs on QNX OS 8.0: the real boot of our image, Plastica's processes start, then how the six processes talk | 2:16–2:33 | `tools/qnx-image.sh` (mkqnximage), `qnx/Makefile` (qcc), `qnx/superd.c` |
| Live state and commands through a resource manager | | `qnx/ctl.c` (`cat /dev/plastica`) |
| Core unit tests | | `make -C tests` (`tests/test_core.c`) |

Condition-monitoring models are trained once at the factory and then frozen. When a machine in the field starts
failing in a way the factory never saw, the model is blind to it, and fixing that today means collecting data,
retraining offline, re-validating and redeploying: weeks, while the machine keeps running blind.

Plastica moves that loop onto the machine. A technician labels 20 recent vibration windows. The controller
learns from them on its own CPU, without pausing its 1 kHz control loop, and a separate guardian process decides,
with evidence the learner never saw, whether the new model is allowed to replace the current one. It switches
between two windows, atomically, and keeps the previous one for an instant rollback.

Every safety property comes from the operating system, not from good behaviour of the learning code. The learner
is treated as untrusted. QNX gives it a CPU budget the kernel enforces, a user without privileges, no access to
the live model, and a deadline. Whatever the learner does, the control loop, the sensing and the diagnosis keep
their priorities, and the only way a new model reaches the machine is through the guardian.

## Results

**On public bearing data (CWRU), with the same C code that runs on QNX** (`tools/eval_offline.py`, five draws
of the lesson; protocol frozen in [docs/PROTOCOL.md](docs/PROTOCOL.md)):

| | Model v1 (factory) | After a 20-window lesson on the device |
|---|---|---|
| Ball faults detected, speeds never trained on (1772/1797 rpm) | **0 %** | **74.6 % ± 6.8** |
| Balanced accuracy, 4 classes, same test | 74.4 % | **91.2 % ± 1.1** |
| False alarms on healthy windows | 0 / 43 | **0 / 43** |
| Guardian verdict | | accept, 5 of 5 draws |

Ball faults never appear in the factory data: v1 has no way to recognise them. The lesson has 5 windows per
class at 1730/1750 rpm; the test is every window at 1772/1797 rpm.

**On the live QNX system** (`tools/scenario.py`, recorded in `sessions/`): with the factory model the monitored
joint showed 0 of 52 ball-fault windows; after a lesson that took 0.45 s of learner CPU, the candidate ran in
shadow for 18 windows, was promoted between two windows, and caught 49 of 49 ball-fault windows with 0 false
alarms on 42 healthy ones. The live stream replays a sample of 24 recorded windows per class; the offline table
above uses every window.

**Every attack failed** on the running system:

| Attack | What happened |
|---|---|
| Poisoned lesson: healthy windows labelled "ball" | Guardian: *refused*, lesson contradicts the trusted model |
| Mislabelled lesson: inner race labelled outer race | Guardian: *refused*, contradicts the trusted model |
| Corrupted candidate: bits flipped after sealing | Guardian: *refused*, CRC-32 mismatch |
| Runaway learner: never answers, burns its CPU | Killed at its deadline, restarted by the supervisor; control, sensing and diagnosis untouched |
| Diagnosis process killed (SIGKILL) | Restarted in 5 to 7 ms with the model that was active |
| Noisy neighbour on every CPU | Control loop, sensing and diagnosis kept running; 0 windows missed |
| Rollback | Previous model back from the next window |

Offline, over ten draws and two starting models, the guardian refused 20 of 20 poisoned and 20 of 20 mislabelled
lessons and accepted 16 of 20 honest ones. The four honest refusals were real regressions: the candidate had
started to confuse outer-race faults with ball faults on the audit memory.

**Same learner and guardian on a different machine** (`tools/eval_har.py`, UCI HAR, a body-worn sensor): a care
monitor that knows sitting, walking and standing learns *lying down* from 20 windows: 0 % → 98.7 % on people it
never saw. In three of five draws the candidate got worse at something it already knew (standing, or one more
false alarm on sitting) and the guardian refused it. Only the 16 input features change between the two domains.

## How it works

```mermaid
flowchart LR
  subgraph QNX["QNX OS 8.0"]
    P["plantd<br/>1 kHz joint control · FIFO 70<br/>vibration DMA · FIFO 65"]
    I["inferd<br/>physics features + active model<br/>(+ shadow) · FIFO 50"]
    G["guardiand<br/>model store · audit memory<br/>verdict · shadow · promotion · FIFO 40"]
    L["learnd<br/>qnxuser · SCHED_SPORADIC 12→5<br/>abilities denied and locked"]
    C["plastica-ctl<br/>/dev/plastica · TCP telemetry"]
    S["superd<br/>starts and restarts all"]
    M[("shared memory<br/>model slots · ring · stats")]
    P -- "pulse per window" --> I
    P -- writes window --> M
    I -- reads one slot index per window --> M
    G -- "MsgSend lesson + replay (deadline)" --> L
    L -- "candidate (reply)" --> G
    G -- "writes slot, then one atomic store" --> M
    C -- "MsgSend commands" --> G
  end
  C <-- "JSON lines" --> D["dashboard<br/>(browser)"]
```

1. **Physics front end** (`core/features.c`). Envelope analysis: band-pass the structural resonance, take the
   magnitude of the analytic signal, look for the impact rates of each fault (inner race, outer race, ball spin)
   in the spectrum of the envelope. Rates are expressed in orders of the shaft speed, so the model follows the
   machine when it changes speed. 16 features, O(n log n), no allocation, identical cost for every window.
2. **Linear head**, class-balanced logistic regression on standardised features. With 20 examples, few
   parameters is what generalises to unseen speeds (a 16-hidden-unit MLP did worse in development).
3. **On-device learner** (`core/learn.c`). Full-batch Adam, cut into steps of fixed cost so the scheduler can
   preempt it. It trains on the lesson plus *replay* (trusted cases kept on the device), and it checks itself:
   if the new class takes over cases of a class the parent recognised on the replay, it lowers the new class's
   bias until the parent's recall is back.
4. **Guardian** (`core/guard.c`), on evidence the learner cannot touch:
   - integrity: CRC-32 and finite weights, checked on the candidate exactly as received;
   - consistency: lesson labels of known classes must not contradict the trusted model; a model-free check
     compares every label with its three nearest trusted cases (a "fault" that looks healthy, or vice versa);
   - false alarms: none added on the healthy audit cases;
   - forgetting: no known class may lose more than 5 points of recall on the audit memory;
   - learning: the new class must be recognised on lesson cases held out by 5-fold cross-validation.
5. **Shadow**: the candidate runs beside the active model on the live machine for 18 windows and may not
   contradict it where the active model is confident about a class it already knows.
6. **Promotion**: one atomic store of a slot index. inferd reads that index once at the start of each window,
   so the switch happens exactly between two windows. Models are also persisted (`/data/plastica/models`).

## Why QNX, and what it enforces

| QNX mechanism | Where | What it guarantees |
|---|---|---|
| `SCHED_SPORADIC` (normal 12, low 5, 4 ms per 20 ms) | `qnx/learnd.c` `sporadic()` | The kernel enforces the learner's CPU budget; past it the learner drops below everything that matters |
| `procmgr_ability()` deny + lock, run as `qnxuser` | `learnd.c` `lock_down()` | The learner can never raise its priority, spawn, map physical memory or register names, and cannot undo that |
| Native message passing, priority inheritance | `guardiand.c` `learn_job()`, `ctl.c` `send_to()` | Lessons and candidates travel only through MsgSend/MsgReply; servers run at their client's priority |
| Pulses and timers | `plantd.c` `control()`, `sensor()`; `inferd.c` | The 1 kHz loop and the window clock are timer pulses; inferd is woken by a pulse per window |
| Process isolation + supervisor | `superd.c` | A dead diagnosis restarts in milliseconds; the model store lives in shared memory owned by no worker |
| Resource manager | `ctl.c` | `cat /dev/plastica` shows the live state; `echo teach > /dev/plastica` runs a command |
| `ClockCycles()` | `plantd.c`, `inferd.c`, `ps_common.c` | Every control tick, window and inference measures its own jitter and execution time |
| Deadline enforced from outside | `guardiand.c` `watchdog_thread()` | `name_attach()` channels set `_NTO_CHF_UNBLOCK`, so a client timeout cannot free you from a runaway server; the guardian kills it instead |

## Run it

| | Tested configuration |
|---|---|
| QNX version | QNX OS 8.0, QNX SDP 8.0 (free non-commercial licence, [QNX Everywhere](https://qnx.software/en/developers/get-started/qnx-everywhere)) |
| Target | x86_64 QNX image in QEMU, built with `mkqnximage --type=qemu` (`tools/qnx-image.sh`), 2 vCPUs, 1 GB; KVM used when `/dev/kvm` is available. `make -C qnx ARCH=aarch64le` builds for a Raspberry Pi |
| Toolchain | `qcc -Vgcc_ntox86_64` (or `-Vgcc_ntoaarch64le`) from the SDP, C11 (`-std=gnu11 -Wall -Wextra -Werror`) |
| Host | Linux, QEMU, Python 3 with NumPy and SciPy, Node 20+ |

```bash
source ~/qnx800/qnxsdp-env.sh
bash scripts/get_data.sh                 # public datasets (CWRU, UCI HAR) into ./data
make host                                # the core as a host library for the Python tools
python3 tools/make_assets.py             # factory model, device memory, recordings pack
make -C qnx                              # QNX processes (ARCH=aarch64le for a Raspberry Pi)
tools/qnx-image.sh && tools/qnx-run.sh   # QNX OS 8.0 image with Plastica started at boot, in QEMU
cd dash && npm install && npm run build && npm start    # http://localhost:8080
```

`python3 tools/scenario.py` plays the whole story (lesson, five attacks, rollback, re-teach) against a running
target and saves what happened. `make -C tests` runs the unit tests of the core on the host.
On the target: `cat /dev/plastica`, `echo "teach" > /dev/plastica`, `echo "teach poison" > /dev/plastica`.

Without a QNX target the dashboard can replay a recorded session: `node dash/server.mjs --replay sessions/demo_tcg.jsonl`,
or as a static page with no server at all: `cd dash && npm run build:static && npx vite preview` (this is what the
[hosted demo](https://plastica-iota.vercel.app/) runs; `?t=<seconds>&paused` jumps to a moment of the recording, `?speed=<x>` changes the pace).

## Honest limits

- **Timing numbers need hardware virtualisation.** Under QEMU without KVM (our build machine) the 1 kHz loop
  sees about 1 % of ticks arrive late in every phase, including the baseline with nothing else running: it is the
  emulator. The functional results above are independent of it. Measurements with KVM/WHPX: `tools/windows/`.
- **The machine and the robot are simulated; the vibration is real.** The windows are CWRU test-rig recordings of
  a motor bearing, replayed as the monitored joint's sensor. The robot arm is a kinematic model.
- **A second acquisition system is not solved by one lesson.** On the CWRU 12 kHz channel (another sensor setup)
  the lesson learned at 48 kHz detects only 5.8 % of ball faults. A lesson on the new sensor is the answer
  Plastica is built for; the offline table reports the failure as it is.
- **CWRU is well known.** The protocol, the disclosure of what was looked at before freezing it, and the second
  domain (UCI HAR) are there so that the result does not rest on one dataset.
- **The guardian refuses some honest lessons** (4 of 20 offline): when ball and outer-race faults overlap in
  the lesson, learning one costs the other on the audit memory, and the guardian says so instead of guessing.

## Evidence of QNX use

Everything that makes learning safe runs as QNX OS 8.0 processes built with `qcc` (`qnx/Makefile`) into a
`mkqnximage` image (`tools/qnx-image.sh`) that starts them at boot. The table in
[Why QNX](#why-qnx-and-what-it-enforces) points to each mechanism by file and function. The recordings in
`sessions/` are the telemetry of those processes running on QNX, and `cat /dev/plastica` on the target prints the
live state from the resource manager.

## Repository

| | |
|---|---|
| `core/` | portable C11: features, model, learner, guardian (same code on QNX and on the host) |
| `qnx/` | the six QNX processes and their shared definitions |
| `dash/` | dashboard (three.js) and the bridge to the device |
| `tools/` | offline evaluation, asset builder, image and run scripts, scenario runner, Windows measurement kit |
| `tests/` | host unit tests of the core |
| `docs/` | protocol and results |
| `sessions/` | recorded runs on QNX |

Data: CWRU Bearing Data Center (Case Western Reserve University), NumPy copy by srigas/CWRU_Bearing_NumPy; UCI
Human Activity Recognition. Robot meshes: Universal Robots `ur_description`, BSD-3-Clause
(`dash/public/robot/LICENSE-ur_description.txt`).

Licence: Apache-2.0. Built by Roberto Vetere (Nuvola Studios) for the QNX Global Hackathon 2026.
