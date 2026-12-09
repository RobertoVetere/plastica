"""Assembles the demo video from the rendered shots and the approved audio mix.

Reads media/render/cut.json: the clips in order, each covering [start, end) seconds of the video timeline from
media/edit.json, with optional fades and an optional alpha overlay. The audio is media/mix.py's output, unchanged.

usage: python3 media/render/assemble.py <clips-dir> <mix.mp3> <out.mp4>
"""
import json
import os
import subprocess
import sys

clips, mix, out = sys.argv[1], sys.argv[2], sys.argv[3]
here = os.path.dirname(os.path.abspath(__file__))
cut = json.load(open(os.path.join(here, 'cut.json')))
edit = json.load(open(os.path.join(here, '..', 'edit.json')))
FPS = 60
T = edit['video_length_s']
assert abs(cut['segments'][-1]['end'] - T) < 1e-6, 'the cut must end where the edit ends'

inputs, filters, labels = [], [], []
for i, s in enumerate(cut['segments']):
    assert i == 0 or abs(s['start'] - cut['segments'][i - 1]['end']) < 1e-6, f"gap before {s['clip']}"
    dur = s['end'] - s['start']
    n = round(s['end'] * FPS) - round(s['start'] * FPS)  # frames, so the cuts land on the same frames as edit.json
    v = len(inputs) // 2
    inputs += ['-i', os.path.join(clips, s['clip'])]
    chain = f"[{v}:v]fps={FPS},trim=end_frame={n},setpts=PTS-STARTPTS,format=yuv420p"
    if 'overlay' in s:
        o = len(inputs) // 2
        inputs += ['-i', os.path.join(clips, s['overlay'])]
        filters.append(f"[{o}:v]fps={FPS},trim=end_frame={n},setpts=PTS-STARTPTS,format=yuva420p[ov{i}]")
        chain = f"[{v}:v]fps={FPS},trim=end_frame={n},setpts=PTS-STARTPTS[base{i}];[base{i}][ov{i}]overlay=format=auto,format=yuv420p"
    if s.get('fade_in'):
        chain += f",fade=t=in:st=0:d={s['fade_in']}"
    if s.get('fade_out'):
        chain += f",fade=t=out:st={dur - s['fade_out']:.4f}:d={s['fade_out']}"
    filters.append(chain + f"[s{i}]")
    labels.append(f"[s{i}]")
filters.append(''.join(labels) + f"concat=n={len(labels)}:v=1:a=0[v]")
a = len(inputs) // 2
inputs += ['-i', mix]
cmd = ['ffmpeg', '-v', 'error', '-y', *inputs, '-filter_complex', ';'.join(filters), '-map', '[v]', '-map', f'{a}:a',
       '-c:v', 'libx264', '-preset', 'slow', '-crf', '17', '-profile:v', 'high', '-pix_fmt', 'yuv420p', '-r', str(FPS),
       '-c:a', 'aac', '-b:a', '320k', '-ar', '48000', '-t', f'{T:.3f}', '-movflags', '+faststart', out]
subprocess.run(cmd, check=True)
print('wrote', out)
