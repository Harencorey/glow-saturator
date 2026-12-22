"""The circuit voices: (1) CLASSIC nulls against an older build, (2) EQ curves vs the analog
prototypes, (3) STRESS compressor curves, release and distortion, (4) magnetic memory.
usage: test_voices.py [old GlowRender binary to null against]"""
import subprocess, sys, numpy as np, soundfile as sf
from scipy.signal import csd, welch
R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"
T = "/tmp/claude-0/ph"
SR = 48000


def render(x, binary=R, sr=SR, **kw):
    sf.write(f"{T}/v_in.wav", np.asarray(x, np.float32), sr, subtype="FLOAT")
    subprocess.run([binary, f"{T}/v_in.wav", f"{T}/v_out.wav", *[f"{k}={v}" for k, v in kw.items()]], check=True, capture_output=True)
    return sf.read(f"{T}/v_out.wav")[0]


def tone(f, db, secs=1.0): return 10 ** (db / 20) * np.sin(2 * np.pi * f * np.arange(int(SR * secs)) / SR)
def lev(seg): return 20 * np.log10(np.sqrt(2 * np.mean(seg ** 2)) + 1e-12)
def harm(y, f0, n=5):
    seg = y[SR // 2: SR]; t = np.arange(len(seg)) / SR; w = np.hanning(len(seg))
    c = [np.sum(seg * w * np.exp(-2j * np.pi * k * f0 * t)) for k in range(1, n + 1)]
    return [20 * np.log10(abs(c[k] / c[0]) + 1e-12) for k in range(1, n)]


ok = True
DRY = dict(wetLevel=-60, dryLevel=0)
loop = sf.read("measure/demo_loop.wav")[0]; loopsr = sf.info("measure/demo_loop.wav").samplerate
if len(sys.argv) > 1:
    print("1. CLASSIC vs the older build (max difference, demo loop):")
    for name, kw in {"default": {}, "tape": dict(type=2, drive=60), "iron": dict(type=1, drive=60), "diode": dict(type=3, drive=60),
                     "comps 10:1 / nuke + colours": dict(dryLevel=0, wetComp=1, wetIn=15, wetRatio=5, wetColour=1, dryComp=1, dryIn=12, dryRatio=7, dryColour=2, dryHpf=1),
                     "EQs both paths": dict(dryLevel=-3, wetEq=1, wetG1=6, wetG2=-5, wetG4=8, dryEq=1, dryG3=7, dryG4=-9)}.items():
        d = np.abs(render(loop, sr=loopsr, **kw) - render(loop, sys.argv[1], sr=loopsr, **kw)).max()
        ok &= d == 0; print(f"  {name:30s} {d:g} {'OK' if d == 0 else 'DIFFERENT'}")

print("2. EQ: error vs the analog circuit, 20 Hz - 20 kHz, 48 kHz session (dB)")
x = np.random.default_rng(0).standard_normal(SR * 20) * 0.03
def curve(**kw):
    a = render(x, **DRY, **kw); b = render(x, **DRY)
    f, p = csd(b, a, SR, nperseg=16384); _, q = welch(b, SR, nperseg=16384); return f, 20 * np.log10(np.abs(p / q))
def analog(kind, f, fc, g, q):
    s = 1j * f / fc; A = 10 ** (g / 40)
    if kind == "bell": h = (s*s + s*A/q + 1) / (s*s + s/(A*q) + 1)
    else: h = A * (A*s*s + np.sqrt(A)/q*s + 1) / (s*s + np.sqrt(A)/q*s + A)
    return 20 * np.log10(np.abs(h))
for name, kind, fc, g, q, kw in [("bell 12k +8 Q1", "bell", 12000, 8, 1, dict(dryF3=12000, dryG3=8, dryQ3=1)),
                                 ("bell 12k -8 Q1", "bell", 12000, -8, 1, dict(dryF3=12000, dryG3=-8, dryQ3=1)),
                                 ("shelf 10k +8", "shelf", 10000, 8, .7, dict(dryF4=10000, dryG4=8, dryQ4=.7)),
                                 ("shelf 10k -9", "shelf", 10000, -9, .7, dict(dryF4=10000, dryG4=-9, dryQ4=.7)),
                                 ("shelf 16k -9", "shelf", 16000, -9, .7, dict(dryF4=16000, dryG4=-9, dryQ4=.7)),
                                 ("shelf 20k -9", "shelf", 20000, -9, .7, dict(dryF4=20000, dryG4=-9, dryQ4=.7)),
                                 ("shelf 20k +9", "shelf", 20000, 9, .7, dict(dryF4=20000, dryG4=9, dryQ4=.7)),
                                 ("bell 200 +8 Q2", "bell", 200, 8, 2, dict(dryF2=200, dryG2=8, dryQ2=2))]:
    row = []
    for v in (0, 1):
        f, m = curve(dryEq=1, dryEqV=v, **kw); b = (f > 20) & (f < 20000)
        row.append(np.abs(m[b] - analog(kind, f[b], fc, g, q)).max())
    ok &= row[1] < (1.5 if fc >= 20000 else 1.0) and row[1] <= row[0] + 0.05;   # (a corner at the very top is the hardest case)
    print(f"  {name:16s} CLASSIC {row[0]:.2f}   OPEN {row[1]:.2f}")
worst = 0.0
for v in (1, 2, 3):   # extreme settings must never run away
    for fc in (12000, 16000, 20000):
        for g in (-18, -9, 9, 18):
            for q in (.1, .7, 10):
                for mix in (0, 50, 100):
                    kw = dict(drive=0, auto=0, wetEq=1, wetEqV=v, wetF4=fc, wetG4=g, wetQ4=q, dryEq=1, dryEqV=v, dryF4=fc, dryG4=-g, dryQ4=q)
                    kw.update({0: DRY, 50: dict(dryLevel=0), 100: {}}[mix])
                    worst = max(worst, np.abs(np.nan_to_num(render(x[:SR // 2], **kw), nan=1e9, posinf=1e9)).max())
good = worst < 20 * np.abs(x).max(); ok &= good; print(f"   extreme high shelves, all new voices, every path: loudest peak {worst:.2f} (input {np.abs(x).max():.2f}) {'OK' if good else 'RUNAWAY'}")
print("   PUNCH: -3 dB-from-peak bandwidth of a 1 kHz bell, Q knob 1 (octaves)")
for g in (2, 4, 6, 9, 12):
    r = []
    for v in (1, 2):
        f, m = curve(dryEq=1, dryEqV=v, dryF2=1000, dryG2=g, dryQ2=1)
        inb = f[(m > m[(f > 900) & (f < 1100)].max() / 2) & (f > 50)]; r.append(np.log2(inb.max() / inb.min()))
    print(f"     +{g:2d} dB: OPEN {r[0]:.2f}  PUNCH {r[1]:.2f}")
f, m = curve(dryEq=1, dryEqV=3, dryF1=60, dryG1=8)
print("   PASSIVE low shelf 60 Hz +8:", "  ".join(f"{c}:{m[np.argmin(abs(f - c))]:+.1f}" for c in (20, 30, 60, 100, 200, 300, 500, 800, 1500, 3000)))

print("3. STRESS: output level (dBFS) for input -36..0, 1 kHz")
for v, vn in ((0, "CLASSIC"), (1, "STRESS")):
    for ri, rn in ((1, "2:1"), (2, "3:1"), (3, "4:1"), (4, "6:1"), (5, "10:1"), (6, "20:1"), (7, "NUKE")):
        print(f"  {vn:8s}{rn:5s}" + " ".join(f"{lev(render(tone(1000, l, 1.6), **DRY, dryComp=1, dryRatio=ri, dryAtk=1, dryRel=100, dryCompV=v)[SR:]):7.1f}" for l in (-36, -30, -24, -18, -12, -6, 0)))
print("   release: seconds until the gain reduction is down to 50 / 10 % after a 0 dBFS tone, Release 300 ms")
for v, ri, rn, held in ((0, 5, "CLASSIC 10:1", 2), (1, 5, "STRESS 10:1, short hit", .1), (1, 5, "STRESS 10:1, held 2 s", 2), (0, 7, "CLASSIC NUKE", 2), (1, 7, "STRESS NUKE", 2)):
    y = render(np.r_[tone(1000, 0, held), tone(1000, -45, 8)], **DRY, dryComp=1, dryRatio=ri, dryAtk=1, dryRel=300, dryCompV=v)[int(held * SR) + 960:]
    e = np.array([lev(y[i:i + 480]) for i in range(0, len(y) - 480, 480)]); gr = e[-20:].mean() - e
    print(f"  {rn:24s}" + "  ".join(f"{np.argmax(gr < gr[0] * p) * .01:.2f}" for p in (.5, .1)) + f"   (from {gr[0]:.1f} dB)")
print("   distortion, 1:1, 200 Hz: H2/H3 dBc and THD % at the threshold (-18) and pushed (-8)")
for v, vn in ((0, "CLASSIC"), (1, "STRESS")):
    for c in (1, 2):
        s = ""
        for l in (-18, -8):
            h = harm(render(tone(200, l), **DRY, dryComp=1, dryRatio=0, dryColour=c, dryCompV=v), 200)
            s += f" | {l}: H2 {h[0]:6.1f} H3 {h[1]:6.1f} THD {100 * np.sqrt(sum(10 ** (a / 10) for a in h)):.2f} %"
        print(f"  {vn:8s}DIST {c + 1}{s}")
print("   detector: 50 Hz tone GR (dB) HPF off/on; 6 kHz GR emphasis off/on (4:1, -6 dBFS)")
for v in (0, 1):
    g = [-6 - lev(render(tone(fq, -6, 1.6), **DRY, dryComp=1, dryRatio=3, dryCompV=v, **k)[SR:]) for fq, k in ((50, {}), (50, dict(dryHpf=1)), (6000, {}), (6000, dict(dryEmph=1)))]
    print(f"  {('CLASSIC', 'STRESS')[v]:8s}" + "  ".join(f"{a:.1f}" for a in g))

print("4. MEMORY: level change (dB), harmonics (dBc), and the quiet-signal change (must be ~0)")
for ty, tn, f0 in ((1, "IRON", 60), (2, "TAPE", 200)):
    for dr in (30, 60, 90):
        a, b = (render(tone(f0, -12), type=ty, drive=dr, mem=k) for k in (0, 1))
        q0, q1 = (render(tone(f0, -60), type=ty, drive=dr, mem=k) for k in (0, 1))
        qd = 20 * np.log10(np.abs(q1 - q0)[SR // 2:].max() / np.abs(q0)[SR // 2:].max() + 1e-12)
        ha, hb = harm(a, f0, 4), harm(b, f0, 4)
        la, lb = (render(loop, sr=loopsr, type=ty, drive=dr, mem=k) for k in (0, 1))
        print(f"  {tn} {f0} Hz drive {dr}: H2 {ha[0]:.1f}->{hb[0]:.1f}  H3 {ha[1]:.1f}->{hb[1]:.1f}  loop level {lev(lb) - lev(la):+.2f}  difference on the loop {lev(lb - la) - lev(la):.0f} dB  quiet residual {qd:.0f} dB")
print("ALL OK" if ok else "FAILURES")
