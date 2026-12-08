# Media for the demo video

| Path | What |
|---|---|
| `voice/narration.mp3` | narration (ElevenLabs), one take; `voice/lines.json` has the cut point of each line |
| `music/plastica.mp3` | score (ElevenLabs Music, "Learning Safely"), 3:00, instrumental |
| `edit.json` | the edit: where each voice line sits in the video, and how the music is placed |

Edit decisions:

- The music's quiet opening sits under the factory model and the undetected ball faults; it fills in as the
  technician starts the lesson.
- The score drops to near silence before the attacks: the voice says "Now, let's try to make it worse" over it, and
  the music slams back in on "A poisoned lesson" (track 86.2 s). The gaps before line 07 are set for that.
- Voice at -16 LUFS; the music ducks under the voice and returns between lines; fade-out over the last 3 s.
- Total length: see `video_length_s` (limit 3:00).
