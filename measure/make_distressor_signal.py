"""Test signal for a compressor (made for fitting the STRESS voice to a UAD Distressor): one file,
printed once per setting. Outside measurement only; nothing here opens the plug-in up.
Layout (48 kHz mono): click | 1 kHz level steps (static curve) | bursts 5 ms..2 s (attack, release,
program dependence) | 200 Hz / 60 Hz steps (distortion) | detector tones | click. Times go to a JSON."""
import json, numpy as np, soundfile as sf
SR = 48000; out = [np.zeros(SR // 2)]; seg = []; t = .5
db = lambda x: 10 ** (x / 20)
def tone(f, l, s):
    n = int(SR * s); x = db(l) * np.sin(2 * np.pi * f * np.arange(n) / SR); k = int(.002 * SR); w = np.linspace(0, 1, k); x[:k] *= w; x[-k:] *= w[::-1]; return x
def add(name, x, gap=.4, **m):
    global t
    seg.append(dict(name=name, start=round(t, 6), length=len(x) / SR, **m)); out.extend([x, np.zeros(int(SR * gap))]); t += len(x) / SR + int(SR * gap) / SR
click = np.zeros(2400); click[0] = .5
add("sync_start", click)
for l in range(-48, 1, 3): add(f"static_{l}", tone(1000, l, 1.0), .15, freq=1000, level_db=l)
for ms in (5, 30, 200, 2000):   # quiet carrier with a loud burst in it: attack going in, release coming out
    q1, b, q2 = int(.3 * SR), int(ms * SR / 1000), int(2.5 * SR); n = q1 + b + q2
    e = np.r_[np.full(q1, db(-40)), np.full(b, db(-3)), np.full(q2, db(-40))]
    add(f"burst_{ms}ms", e * np.sin(2 * np.pi * 2000 * np.arange(n) / SR), 1.0, freq=2000, burst_ms=ms, on=.3)
for f in (200, 60):
    for l in (-30, -24, -18, -12, -6, 0): add(f"thd_{f}_{l}", tone(f, l, .8), .2, freq=f, level_db=l)
for f in (30, 60, 100, 200, 1000, 3000, 6000, 10000, 15000): add(f"detector_{f}", tone(f, -12, .8), .3, freq=f, level_db=-12)
add("sync_end", click)
x = np.concatenate(out); sf.write("measure/distressor_kit/distressor_test_signal.wav", x, SR, subtype="PCM_24")
json.dump(dict(sr=SR, segments=seg), open("measure/distressor_kit/distressor_test_signal.json", "w"), indent=1); print(len(x) / SR, "s")
