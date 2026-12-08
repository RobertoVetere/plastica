# Demo video script (under 3 minutes)

Screen: the dashboard at 1920×1080, live from QNX (or `node dash/server.mjs --replay sessions/<run>.jsonl`).
Voice-over in English. Music: none or an original/royalty-free track (no third-party copyrighted music).

| Time | Screen | Voice-over |
|---|---|---|
| 0:00 to 0:12 | Full dashboard, robot turning, lanes filling | "This robot's elbow bearing is monitored by a model trained at the factory. Every third of a second, a real vibration window. Watch the second row." |
| 0:12 to 0:25 | Zoom on lanes: purple truth, red/white-outlined active | "These are ball faults. The factory never saw one, so the model calls them something else. Zero percent detected." |
| 0:25 to 0:40 | Click **Teach**. Pipeline lights up step by step | "A technician labels twenty windows. The controller learns from them on its own CPU, in a sandboxed process that QNX keeps on a budget, without privileges, and without access to the live model." |
| 0:40 to 0:55 | Guardian table, then Shadow lane turns on | "A separate guardian judges the candidate on evidence the learner never saw: nothing forgotten, no new false alarms, and the new fault recognised on cases it did not train on. Then it runs in shadow, next to the live model." |
| 0:55 to 1:08 | Lineage gen 0 → gen 1, lanes turn purple, KPI to ~100 % | "Promotion is one atomic store, exactly between two windows. The machine now catches ball faults. The old model is one click away." |
| 1:08 to 1:15 | Real-time card | "The learner only gets the CPU time the 1 kHz control loop leaves free. QNX enforces it." |
| 1:15 to 1:50 | Click the attacks one by one; log shows each refusal | "Now let's try to make it worse. A poisoned lesson: refused. Mislabelled: refused. A candidate corrupted after sealing: refused by its checksum. A learner that runs away: QNX's sporadic scheduler keeps it below everything that matters, and the guardian kills it at its deadline." |
| 1:50 to 2:10 | Kill the diagnosis; noisy neighbour | "Kill the diagnosis process: back in milliseconds, with the model that was active. Burn every CPU: diagnosis keeps running, and the learner simply waits its turn." |
| 2:10 to 2:30 | README results table | "Offline, on public bearing data, the same C code takes a never-seen fault from zero to seventy-five percent at speeds it never trained on, with zero false alarms. The same learner and guardian teach a wearable to recognise lying down." |
| 2:30 to 2:50 | Architecture diagram | "Six QNX processes. Message passing, sporadic scheduling, locked abilities, a resource manager and a supervisor. The learner is treated as hostile, and the operating system is what makes learning on the machine safe." |
| 2:50 to 2:58 | Logo + tagline | "Plastica. It learns on the machine. It can never make the machine worse." |

Capture tips: run `python3 tools/scenario.py --record sessions/video.jsonl` against the target with KVM/WHPX so the
real-time numbers are representative; record the browser with OBS at 1080p60; the dashboard needs no interaction
during replay.
