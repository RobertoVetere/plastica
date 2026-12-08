import json, subprocess, sys
name, music = sys.argv[1], sys.argv[2]
E = json.load(open(f'{name}.edit.json')); P = E['lines']; T = E['video_length_s']; n = len(P)
MUSIC_LUFS = -24          # overall bed level, well under the voice (-16)
inp, f = [], []
for i, l in enumerate(P):
    inp += ['-i', f"{name}/{l['file']}"]; ms = int(l['video_start'] * 1000)
    f.append(f"[{i}:a]adelay={ms}|{ms},apad[v{i}]")
f.append(''.join(f'[v{i}]' for i in range(n)) + f"amix=inputs={n}:normalize=0:duration=longest,atrim=0:{T},asplit=2[voice][key]")
inp += ['-ss', str(E['music']['track_offset_s']), '-i', music]
f.append(f"[{n}:a]aresample=48000,loudnorm=I={MUSIC_LUFS}:TP=-3,atrim=0:{T},afade=t=out:st={T-3}:d=3[mus]")
# gentle ducking: low ratio, slow attack and long release, so the bed eases down ~3-4 dB instead of pumping
f.append("[key]aformat=channel_layouts=stereo,lowpass=f=3000[k2];[mus][k2]sidechaincompress=threshold=0.05:ratio=2:knee=6:attack=250:release=1800:makeup=1[duck]")
f.append("[voice]aformat=channel_layouts=stereo[v2];[v2][duck]amix=inputs=2:normalize=0,alimiter=limit=0.89[out]")
subprocess.run(['ffmpeg', '-v', 'error', '-y', *inp, '-filter_complex', ';'.join(f), '-map', '[out]', '-c:a', 'libmp3lame', '-b:a', '256k', f'{name}_mix_preview.mp3'], check=True)
E['music'].update({'level_lufs': MUSIC_LUFS, 'ducking': 'sidechain ratio 2, threshold 0.05, attack 250 ms, release 1800 ms (about 3-4 dB, no pumping)'})
E['music'].pop('duck_under_voice_db', None)
json.dump(E, open(f'{name}.edit.json', 'w'), indent=1)
