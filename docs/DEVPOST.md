# Devpost submission: Plastica

Category: **Robotics & Medical**. Bonus: **Best use of QNX-specific Technologies**.

Links: live dashboard [https://plastica-iota.vercel.app/](https://plastica-iota.vercel.app/) (replay of a session recorded on QNX) · code [github.com/RobertoVetere/plastica](https://github.com/RobertoVetere/plastica) · video `media/plastica-demo.mp4`

## Tagline (one line)

A machine that learns a new fault from 20 examples on its own QNX controller, while it keeps working, and can never be made worse by what it learns.

## Inspiration

Condition-monitoring models are trained once, at the factory, and then frozen. When a machine in the field starts failing in a way the factory never saw, the model is blind to it. Fixing that today means collecting data, retraining offline, re-validating and redeploying: weeks, while the machine keeps running blind. The obvious answer, letting the machine learn on site, is exactly what nobody in safety-critical work wants: learning code that can change what a controller believes, running next to a control loop.

We wanted to see whether a real-time operating system could make on-device learning safe by construction rather than by good intentions.

## What it does

A technician labels 20 recent vibration windows of a robot joint's bearing (5 per class, including a fault type the factory model has never seen). Plastica then, on the controller itself:

1. computes physics features (envelope analysis at the bearing's fault frequencies) for the lesson;
2. sends the lesson, plus trusted cases the device keeps in memory, to a sandboxed learner process;
3. cross-validates (every lesson case is predicted by a model that did not train on it);
4. lets a guardian process judge the candidate on evidence the learner never saw: integrity (CRC-32), consistency of the labels with what the device already knows, false alarms and forgetting on an audit memory, and whether the new class was really learned;
5. runs the candidate in shadow next to the live model on the working machine;
6. promotes it with one atomic store, exactly between two vibration windows, keeping the previous model for an instant rollback.

On public bearing data (CWRU), with the same C code that runs on QNX, detection of the new fault goes from 0 % to 74.6 % at speeds never trained on, balanced accuracy from 74 % to 91 %, with zero false alarms. On the live QNX system the joint went from 0 of 52 ball-fault windows to 49 of 49 after the lesson.

Then we try to break it, live: a poisoned lesson, a mislabelled lesson, a corrupted candidate, a learner that runs away, killing the diagnosis process, and a noisy neighbour on every CPU. None of them changes what the machine believes, and none of them disturbs the control loop.

## How we built it

Six QNX OS 8.0 processes, all in C, plus a portable C11 core shared with the host tools:

- **plantd** (SCHED_FIFO 70 and 65): the robot's 1 kHz joint control loop and a 0.34 s vibration "DMA", both driven by timer pulses. Every tick measures its own jitter with `ClockCycles()`.
- **inferd** (FIFO 50): physics features and the active model on every window, plus the shadow model when there is one. It reads one atomic slot index per window, so a model switch is always between two windows.
- **learnd**: the untrusted learner. `SCHED_SPORADIC` (priority 12, 4 ms budget every 20 ms, drops to 5), runs as `qnxuser`, and has its abilities denied **and locked** with `procmgr_ability()` so it can never raise its priority, spawn, map physical memory or register names. It has no access to the shared memory: it only sees what the guardian sends and can only answer with a candidate.
- **guardiand** (FIFO 40): owns the model store and the device memory, talks to the learner only through MsgSend/MsgReply, enforces the learner's deadline, audits, shadows, promotes and rolls back.
- **plastica-ctl**: a resource manager at `/dev/plastica` (`cat` it, or `echo "teach" > /dev/plastica`) and the TCP telemetry for the dashboard.
- **superd**: creates the shared memory, starts everything and restarts what dies.

A three.js dashboard (with an open-licensed UR5e arm driven by the joint positions from QNX) shows the live diagnosis, the lesson pipeline, the guardian's checks and the real-time measurements.

## Challenges we ran into

- **A timeout does not free you from a runaway server.** Channels created by `name_attach()` have `_NTO_CHF_UNBLOCK`, so a client's `TimerTimeout` only asks the server to let go, and a runaway learner never does. Our first runaway test froze the guardian. The fix is to enforce the deadline from outside: a watchdog thread kills the learner, which ends the MsgSend, and the supervisor restarts it.
- **A noisy neighbour above the network stack starves the network.** Our first CPU hog at priority 45 cut the dashboard off, because io-sock runs at 21. That is QNX doing exactly what it promises; we moved the hog to 19, below networking and above the learner.
- **Learning that generalises from 20 cases.** A small MLP overfit and did not transfer to unseen speeds. A linear head on physics features expressed in orders of the shaft speed did. We chose it on a development split and a speed-shift check that never touched the test speeds, and froze the protocol before the final run.
- **Poison aimed at a class the device does not know yet.** The trusted model cannot judge labels of a class it has never seen, so we added a model-free check: a "fault" whose three nearest trusted cases are all healthy is suspicious.
- **Timing under emulation.** Without KVM, QEMU delays about 1 % of 1 kHz ticks in every phase, including the idle baseline. We report that as an emulator artefact and provide a measurement kit for hardware virtualisation.

## Accomplishments that we're proud of

- The learner is treated as hostile and the OS, not the learner, guarantees safety: budgeted CPU, locked privileges, no shared memory, a deadline, and a guardian that only trusts evidence the learner never saw.
- Every attack failed on the running system, and offline the guardian refused 20 of 20 poisoned and 20 of 20 mislabelled lessons.
- The same learner and guardian, unchanged, teach a wearable care monitor to recognise lying down from 20 windows (0 % to 98.7 % on people it never saw), and refuse the three candidates (of five) that got worse at something it already knew.
- One atomic store promotes a model, one atomic store rolls it back, and the diagnosis process restarts in milliseconds with the model that was active.

## What we learned

That "can the model learn?" is the easy question. The hard one is "who decides that it may?", and a real-time microkernel answers it better than any amount of defensive code inside the learner: priorities, budgets, abilities and message passing turn on-device learning into something you can reason about.

We also learned to report what does not work: a lesson learned on one sensor does not transfer to a different acquisition system (5.8 % on the 12 kHz channel), and the guardian refuses some honest lessons when two fault types overlap. Both are in the README with their numbers.

## What's next

- Run on a Raspberry Pi 5 with a real accelerometer on a motor (the build for aarch64 is already there).
- Lessons per sensor and per machine, with the guardian's audit memory growing from confirmed field cases.
- Signed lessons and candidates, so that a lesson can be traced to a technician.

## Built with

QNX OS 8.0, QNX SDP 8.0 (qcc), QEMU, C11, Python (NumPy, SciPy) for offline evaluation, three.js, Node.js.

## How we used AI

The project was built by an AI coding agent (Claude) directed and reviewed by Roberto Vetere. The agent wrote the C core, the QNX processes, the tools, the dashboard and this text; it ran every experiment and the QNX image in QEMU. The design decisions (treat the learner as untrusted, the guardian's rules, the protocol frozen before the final test) were discussed and checked by the author. On the device, Plastica itself uses no generative AI: the learner is a small logistic regression trained by gradient descent on the controller's CPU.

## Evidence of QNX use (for reviewers)

`qnx/learnd.c` (`SCHED_SPORADIC`, `procmgr_ability()` deny + lock, drop to `qnxuser`), `qnx/guardiand.c` (`MsgSend` with a learner deadline enforced by a watchdog, `ConnectServerInfo`, model store), `qnx/plantd.c` (timer pulses, `MsgReceivePulse`, `ClockCycles()`), `qnx/inferd.c` (`name_attach`, pulses, atomic model switch), `qnx/ctl.c` (resource manager `/dev/plastica`), `qnx/superd.c` (`posix_spawn` supervisor), `qnx/Makefile` (qcc, x86_64 and aarch64le), `tools/qnx-image.sh` (mkqnximage), `sessions/` (recorded runs on QNX OS 8.0).
