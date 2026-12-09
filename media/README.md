# Media for the demo video

| Path | What |
|---|---|
| `voice/narration.mp3` | narration (ElevenLabs), one take; `voice/lines.json` has the cut point of each line |
| `music/plastica.mp3` | score (ElevenLabs Music, "Learning Safely"), 3:00, instrumental |
| `edit.json` | the edit: where each voice line sits in the video, and how the music is placed |
| `plastica-demo.mp4` | the finished video: H.264 1080p60, AAC, 2:43 |
| `render/` | frame-by-frame capture of the dashboard (`frames.mjs`, `shots.mjs`), the cut (`cut.json`) and the assembly (`assemble.py`) |
| `remotion/` | animated parts made with Remotion: offline results, the real QNX boot, architecture, end card |

Edit decisions:

- The music's quiet opening sits under the factory model and the undetected ball faults; it fills in as the
  technician starts the lesson.
- The score drops to near silence before the attacks: the voice says "Now, let's try to make it worse" over it, and
  the music slams back in on "A poisoned lesson" (track 86.2 s). The gaps before line 07 are set for that.
- Voice at -16 LUFS, music bed at -25 LUFS; gentle ducking under the voice (ratio 2, slow attack and release, about 3-4 dB) so it never pumps; fade-out over the last 3 s. `mix.py` renders the audio mix.
- Total length: see `video_length_s` (limit 3:00).

## How the video is built

Nothing is screen-recorded and nothing is invented: the dashboard replays `sessions/demo_tcg.jsonl`, recorded on
QNX, and every other number on screen comes from the README or a captured log.

1. **The dashboard**: `render/frames.mjs` opens the static build (`dash`, `npm run build:static`) with `?capture`,
   replaces the page clock with a virtual one and, for every frame, moves the session clock and a 2D camera over the
   dashboard as `render/shots.mjs` says, advances 1/60 s and grabs the frame. Session time follows the voice
   (`session`: video seconds → session seconds); the lesson and the attacks play slower than recorded so each step
   is readable, the quiet stretches faster.
2. **The session was not re-recorded.** This machine has no KVM, so a new recording would have the same emulator
   timing; the real-time card keeps its on-screen note ("recorded on QNX OS 8.0 in QEMU without KVM · timings not
   representative").
3. **The QNX boot** (`remotion/src/data/qnx-console.json`): `tools/qnx-image.sh`, then `tools/qnx-run.sh`, every
   console line timestamped as it appeared. QEMU runs in TCG here, so the generic boot is shown fast-forwarded (the
   factor is on screen) and Plastica's own lines at real speed. The stock QNX `sshd` in that image faults under TCG
   (`Memory fault`); it is left as it happened and is not part of Plastica.
4. **Remotion** renders the results, the boot terminal, the architecture and the end card at 1080p60.
5. **Assembly**: `render/assemble.py` cuts the clips to the frames of `edit.json`, adds the fades from `cut.json` and
   muxes `mix.py`'s audio unchanged.

```bash
# dashboard shots (dash built with `npm run build:static`, served with `npx vite preview --port 4174`)
cd media/render && npm install && for s in learn attack; do node frames.mjs ./shots.mjs $s out/$s.mp4; done
# animated parts
cd ../remotion && npm install && node render.mjs           # -> remotion/out/*.mp4
# audio: split voice/narration.mp3 at voice/lines.json into plastica/NN.wav, copy edit.json to plastica.edit.json, then
python3 ../mix.py plastica ../music/plastica.mp3           # -> plastica_mix_preview.mp3
# cut and mux (all clips in one folder)
python3 ../render/assemble.py <clips-dir> plastica_mix_preview.mp3 plastica-demo.mp4
```
