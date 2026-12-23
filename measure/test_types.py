"""EQ band types: shape, Dry/Wet phase lock, clicks when switching type, stability at extreme settings, band solo and mute."""
import subprocess, numpy as np, soundfile as sf
from scipy.signal import welch, csd, butter, sosfiltfilt
R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"; T = "/tmp/claude-0/ph"; SR = 48000
N = ["bell", "low shelf", "high shelf", "tilt", "low cut 12", "low cut 24", "high cut 12", "high cut 24", "notch", "band pass", "all pass"]
DRY = dict(wetLevel=-60, dryLevel=0)
def render(x, *a, **kw):
    sf.write(f"{T}/t_in.wav", np.asarray(x, np.float32), SR, subtype="FLOAT")
    subprocess.run([R, f"{T}/t_in.wav", f"{T}/t_out.wav", *[f"{k}={v}" for k, v in kw.items()], *a], check=True, capture_output=True); return sf.read(f"{T}/t_out.wav")[0]
ok = True
def check(c, m): global ok; ok &= bool(c); print(("  OK    " if c else "  FAIL  ") + m)
x = np.random.default_rng(0).standard_normal(SR * 16) * .03
def tf(num, den):
    f, p = csd(den[SR:], num[SR:], SR, nperseg=16384); _, q = welch(den[SR:], SR, nperseg=16384); return f, p / q
base = render(x, **DRY)
def curve(**kw): f, h = tf(render(x, **DRY, dryEq=1, dryEqV=1, **kw), base); return lambda hz: 20 * np.log10(abs(h[np.argmin(abs(f - hz))]) + 1e-9)
print("shape at 1 kHz corner (dB), band 6 so none of this leans on the old shelf switches:")
want = {1: ((100, 6), (10000, 0)), 2: ((100, 0), (10000, 6)), 3: ((50, -6), (18000, 6)), 4: ((1000, -3), (250, -17.6), (8000, 0)), 5: ((1000, -3), (250, -44), (8000, 0)),
        6: ((1000, -3), (4000, -17.6), (100, 0)), 7: ((1000, -3), (4000, -44), (100, 0)), 8: ((1000, -60), (500, 0), (2000, 0)), 9: ((1000, 0), (250, -30), (4000, -30)), 10: ((100, 0), (1000, 0), (10000, 0))}
for t, pts in want.items():
    c = curve(dryB6=1, dryT6=t, dryF6=1000, dryG6=6, dryQ6=4 if t in (8, 9) else .707)
    got = [(hz, c(hz), w) for hz, w in pts]
    good = all((g < -35) if w == -60 else (g < w + 4) if w <= -22 else abs(g - w) < .8 for _, g, w in got)
    check(good, f"{N[t]:12s}" + "  ".join(f"{hz} Hz {g:+.1f}" for hz, g, _ in got))
print("phase lock: worst wet/dry phase with the type on the wet path only, 50/50 Mix (deg)")
kw = dict(drive=0, density=0, dryLevel=0)
f, h0 = tf(render(x, solo=1, **kw, dryEq=0), render(x, solo=2, **kw))
for t in range(1, 11):
    k = dict(kw, wetEq=1, wetEqV=1, wetB6=1, wetT6=t, wetF6=1000, wetG6=6, wetQ6=2 if t in (8, 9) else .707)
    f, h = tf(render(x, solo=1, **k), render(x, solo=2, **k)); m = (f > 100) & (f < 16000) & (abs(h) > .05)
    ph = np.degrees(abs(np.angle(h[m] / h0[m]))).max()
    if t == 10: check(ph > 150, f"{N[t]:12s}{ph:5.1f}  (this one is meant to turn the phase)")
    else: check(ph < 3, f"{N[t]:12s}{ph:5.1f}")
print("switching type every 0.4 s on a 1 kHz tone (above 4 kHz, dB re the tone):")
tone = .1 * np.sin(2 * np.pi * 1000 * np.arange(SR * 6) / SR)
for a, seq in (("dry", (5, 8, 1, 10, 3, 7, 0, 9, 4, 6, 2)), ("wet", (5, 8, 1, 10, 3, 7, 0, 9, 4, 6, 2))):
    args = [f"{a}Eq=1", f"{a}EqV=1", f"{a}B6=1", f"{a}F6=1000", f"{a}G6=6", f"{a}Q6=1"]
    for i, t in enumerate(seq): args += [f"at={.5 + .4 * i}", f"{a}T6={t}"]
    y = render(tone, *args, drive=0, **(DRY if a == "dry" else {})); r = sosfiltfilt(butter(8, 4000, "highpass", fs=SR, output="sos"), y)[9600:-9600]
    v = 20 * np.log10(abs(r).max() / .1); check(v < -25, f"{a}: worst {v:.0f} dB")
print("extremes (every type, 20 Hz / 20 kHz, Q 0.1 and 10, both paths):")
w = 0; grow = 0
for t in range(11):
    for fc in (20, 20000):
        for q in (.1, 10):
            y = render(x[:SR * 3], auto=0, drive=0, dryLevel=0, wetEq=1, wetEqV=1, wetB6=1, wetT6=t, wetF6=fc, wetG6=18, wetQ6=q, dryEq=1, dryEqV=1, dryB6=1, dryT6=t, dryF6=fc, dryG6=-18, dryQ6=q)
            y = np.nan_to_num(abs(y), nan=1e9, posinf=1e9); w = max(w, y.max()); grow = max(grow, y[-SR:].max() / (y[SR:2 * SR].max() + 1e-6))
check(w < 20 and grow < 2, f"nothing runs away: loudest peak {w:.2f} (a +18 dB shelf at Q 10 resonates, as it always has), end vs start x{grow:.2f}")
print("solo and mute (wet band at 1 kHz, Q 2):")
k = dict(wetEq=1, wetEqV=1, wetF2=1000, wetQ2=2, wetG2=.02); b = render(x, **k)
f, s = tf(render(x, bsPath=2, bsBand=1, **k), b); g = lambda h, hz: 20 * np.log10(abs(h[np.argmin(abs(f - hz))]) + 1e-9)
check(abs(g(s, 1000)) < .5 and g(s, 125) < -15, f"solo: 1 kHz {g(s, 1000):+.1f}, 125 Hz {g(s, 125):+.1f}")
f, s = tf(render(x, muPath=2, muMask=2, **k), b); check(g(s, 1000) < -35 and abs(g(s, 125)) < 1, f"mute: 1 kHz {g(s, 1000):+.1f}, 125 Hz {g(s, 125):+.1f}")
f, s = tf(render(x, muPath=2, muMask=1 | 8, **dict(k, wetF1=200, wetF4=5000)), b); check(g(s, 60) < -30 and g(s, 16000) < -30 and abs(g(s, 1000)) < 2.5, f"both shelves muted: 60 Hz {g(s, 60):+.1f}, 1 kHz {g(s, 1000):+.1f}, 16 kHz {g(s, 16000):+.1f}")
print("ALL OK" if ok else "FAILURES")
