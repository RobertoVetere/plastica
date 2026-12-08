# Voice-over for ElevenLabs

One audio file per line, named exactly as below (01.mp3, 02.mp3…), so the edit can cut each shot to its line.
Written for the ear: "Q-N-X" and numbers in words keep the pronunciation right. Same narrator as the Lifeline
video.

Voice design prompt: "Male narrator, mid-thirties, neutral international English accent, warm and calm,
serious but not dramatic, documentary tone, close microphone, clean studio recording, no reverb."
Settings: Eleven v3 (or Multilingual v2), stability 50 %, similarity 75 %, style 10 %, speed 1.0,
MP3 44.1 kHz 192 kbps.

| File | Shot | Line |
|---|---|---|
| 01 | dashboard, robot | This robot's elbow bearing is watched by a model trained at the factory. Every third of a second, a real vibration window. Watch the second row. |
| 02 | lanes | These are ball faults. The factory never saw one, so the model calls them something else. Zero percent detected. |
| 03 | Teach, pipeline | A technician labels twenty windows. The controller learns from them on its own CPU, in a sandboxed process that Q-N-X keeps on a budget, without privileges, and without access to the live model. |
| 04 | guardian, shadow | A separate guardian judges the candidate on evidence the learner never saw. Nothing forgotten. No new false alarms. The new fault recognised on cases it did not train on. Then it runs in shadow, next to the live model. |
| 05 | promotion | Promotion is one atomic switch, exactly between two windows. The machine now catches ball faults… and the old model is one click away. |
| 06 | real-time card | The learner only gets the CPU time the one-kilohertz control loop leaves free. Q-N-X enforces it. |
| 07 | attacks | Now, let's try to make it worse. A poisoned lesson: refused. Mislabelled: refused. A candidate corrupted after sealing: refused by its checksum. A learner that runs away: Q-N-X's sporadic scheduler keeps it below everything that matters, and the guardian kills it at its deadline. |
| 08 | kill + noisy neighbour | Kill the diagnosis process: back in milliseconds, with the model that was active. Burn every CPU: diagnosis keeps running, and the learner simply waits its turn. |
| 09 | results | On public bearing data, the same C code takes a never-seen fault from zero to seventy-five percent, at speeds it never trained on, with zero false alarms. The same learner and guardian teach a wearable to recognise lying down. |
| 10 | architecture | Six Q-N-X processes. Message passing, sporadic scheduling, locked-down abilities, a resource manager, and a supervisor. The learner is treated as hostile… and the operating system is what makes learning on the machine safe. |
| 11 | title card | [warm] Plastica. It learns on the machine. It can never make the machine worse. |

## Single take (what was actually recorded)

The narration may arrive as one file per video (`lifeline.mp3`, `plastica.mp3`), generated with Multilingual v2
and a `<break time="2.0s" />` between lines. Split it back into the numbered lines with
`ffmpeg -i <file> -af silencedetect=noise=-40dB:d=1.5 -f null -` (each 2 s break marks the end of a line).

## Recorded narration

`media/voice/narration.mp3` is the take used in the video (ElevenLabs, voice "Jarnathan", one file). It came
without the 2 s breaks, so it was split with word timestamps (faster-whisper `small.en`) instead:
`media/voice/lines.json` gives each line's cut points, half-way through the breath between lines. To rebuild the
numbered files, loudness-normalised for the mix (-16 LUFS, -1.5 dBTP):

```bash
ffmpeg -i media/voice/narration.mp3 -af loudnorm=I=-16:TP=-1.5:LRA=7 -ar 48000 -ac 1 /tmp/norm.wav
python3 -c "import json,subprocess;[subprocess.run(['ffmpeg','-v','error','-y','-i','/tmp/norm.wav','-ss',str(l['start']),'-to',str(l['end']),l['file']]) for l in json.load(open('media/voice/lines.json'))]"
```
