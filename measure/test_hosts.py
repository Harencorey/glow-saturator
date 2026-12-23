"""What hosts do to the plug-in: sample-rate changes, any buffer size, mono / stereo / sidechain; plus switching a spectral band off,
the fastest attacks, the cut filters' corner frequency, and soloing an EQ band at either end of the Mix.
usage: test_hosts.py [folder with GlowSession_artefacts and GlowRender_artefacts]"""
import subprocess, sys, tempfile, itertools, numpy as np, soundfile as sf
from concurrent.futures import ThreadPoolExecutor
from scipy.signal import butter, sosfiltfilt
B = sys.argv[1] if len(sys.argv) > 1 else "plugin/build-linux"
S, R = (f"{B}/{n}_artefacts/Release/{n}" for n in ("GlowSession", "GlowRender"))
T = tempfile.mkdtemp(); ids = itertools.count(); ok = True; pool = ThreadPoolExecutor(6); SR = 48000
def check(c, m): global ok; ok &= bool(c); print(("  OK    " if c else "  FAIL  ") + m, flush=True)
def tmp(e): return f"{T}/{next(ids)}.{e}"
def wav(x, sr=SR): f = tmp("wav"); sf.write(f, np.asarray(x, np.float32), sr, subtype="FLOAT"); return f
def go(*a):
    r = subprocess.run([*map(str, a)], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(r.stdout + r.stderr)
def session(**k): f = tmp("xml"); go(S, "save", f, *[f"{i}={v}" for i, v in k.items()]); return f
def run(s, x, sr=SR, sc=None, **k):
    f = tmp("wav"); go(S, "run", s, wav(x, sr), f, *[f"{i}={v}" for i, v in k.items()], *([f"sc={wav(sc, sr)}"] if sc is not None else [])); return sf.read(f, always_2d=True)[0]
def render(x, *a, sr=SR, **k): f = tmp("wav"); go(R, wav(x, sr), f, *[f"{i}={v}" for i, v in k.items()], *a); return sf.read(f)[0]
def db(v): return 20 * np.log10(np.abs(v) + 1e-12)
def pink(n, sr=SR, seed=1):
    w = np.fft.rfft(np.random.default_rng(seed).standard_normal(n)) / np.sqrt(np.maximum(np.fft.rfftfreq(n, 1 / sr), 20)); w = np.fft.irfft(w, n); return .05 * w / w.std()
def tone(f, n, a, sr=SR): return a * np.sin(2 * np.pi * f * np.arange(n) / sr)
def gain(y, f, a, sr=SR):   # level of a steady tone over time, dB re what went in
    z = y * np.exp(-2j * np.pi * f * np.arange(len(y)) / sr); so = butter(2, 150, fs=sr, output="sos"); return db(2 * (sosfiltfilt(so, z.real) + 1j * sosfiltfilt(so, z.imag)) / a)

print("sample-rate change: prepared again at the new rate = opened fresh there (largest difference)")
# (left out: Keep Lows and an all-pass band, which fade in over 20 ms on a brand-new instance only)
full = dict(mix=50, keepLows=0, hpf=100, wetEqOn=1, wetEqDynRange2=-12, wetEqDynThresh2=-45, wetEqDynSpectral3=1, wetEqDynRange3=-12, wetEqDynSens3=80, wetEqBand5On=1, wetEqType5=6, wetEqFreq5=9000,
            dryEqOn=1, dryEqDynRange3=-9, dryEqDynThresh3=-50, dryEqGain4=4, wetCompOn=1, wetCompInput=12, dryCompOn=1, dryCompInput=12, driveType=1, odd=80)
s = session(**full); rates = (44100, 48000, 88200, 96000)
def change(p): a, b = p; n = int(b * .6); x = pink(n, b) + tone(3150, n, .1, b); x = np.c_[x, x]; return a, b, np.abs(run(s, x, b, rate2=a) - run(s, x, b)).max()
for a, b, d in pool.map(change, [(a, b) for a in rates for b in rates if a != b]): check(d == 0, f"{a} -> {b}: {d:g}")

print("buffer size: gain of a keyed band after the key stops (3 kHz tone, dB)")
n = SR * 2; key = pink(n) * .1; key[:SR] += tone(3150, SR, .3); probe = tone(3150, n, .05)
blocks = (16, 32, 48, 64, 100, 128, 256, 512, 1000, 1024, 2048, 0)
for name, extra, tol in (("spectral", dict(dryEqDynSpectral3=1, dryEqDynSens3=80), .75), ("dynamic", dict(dryEqDynThresh3=-40), .75)):
    q = session(mix=0, autoGain=0, dryEqOn=1, dryEqFreq3=3150, dryEqQ3=1, dryEqDynRange3=-18, dryEqDynExt3=1, dryEqDynAttack3=5, dryEqDynRelease3=60, **extra)
    g = dict(zip(blocks, pool.map(lambda bl: gain(run(q, np.c_[probe, probe], sc=np.c_[key, key], block=bl)[:, 0], 3150, .05), blocks)))
    seg = slice(int(SR * .5), int(SR * 1.6)); w = {k: np.abs(v[seg] - g[32][seg]).max() for k, v in g.items()}
    check(max(w.values()) < tol and g[32][int(SR * .9)] < -10, f"{name}: held at {g[32][int(SR * .9)]:.1f}; worst difference from 32-sample buffers: " + "  ".join(f"{k or 'irregular'}: {v:.2f}" for k, v in w.items()))

print("channels and sidechain: finite, both sides alike, and the key does something")
for ch, sc in itertools.product((1, 2), (0, 1, 2)):
    q = session(mix=50, autoGain=0, wetEqOn=1, wetEqDynRange2=-12, wetEqDynThresh2=-40, wetEqDynExt2=1, wetEqDynSpectral3=1, wetEqDynRange3=-12, wetCompOn=1, wetCompExt=1, wetCompInput=12)
    x = np.repeat(pink(SR)[:, None], ch, 1); k = np.repeat(pink(SR, seed=5)[:, None] * 6, sc, 1) if sc else None
    y = run(q, x, sc=k, block=0); alike = ch == 1 or np.abs(y[:, 0] - y[:, 1]).max() == 0; lv = db(y[SR // 2:].std())
    if sc == 0: ref = lv
    check(np.isfinite(y).all() and alike and (sc == 0 or lv < ref - 3), f"{('mono', 'stereo')[ch - 1]}, sidechain {('none', 'mono', 'stereo')[sc]}: {lv:.1f} dB")

print("switching a spectral band off with Release at 2000 ms (cut left, dB; clicks above 9 kHz re the tone)")
loud = tone(3150, SR * 3, .1); band = dict(wetLevel=-60, dryLevel=0, dryEq=1, dryEqV=1, dryF3=3150, dryQ3=.6, dryDR3=-12, dryDS3=1, dryDN3=100, dryDA3=5, dryDL3=2000, block=64)
for name, off in (("the band", "dryB3=0"), ("the EQ", "dryEq=0"), ("Spectral itself", "dryDS3=0")):
    y = render(loud, "at=1.5", off, *(["dryDR3=0"] if off == "dryDS3=0" else []), **band); g = gain(y, 3150, .1); c = lambda s0, s1: g[int(s0 * SR):int(s1 * SR)]
    hf = sosfiltfilt(butter(8, 9000, "highpass", fs=SR, output="sos"), y); k = db(np.abs(hf[int(1.49 * SR):int(1.6 * SR)]).max() / .1)
    check(c(1.3, 1.4).mean() < -8 and abs(c(1.56, 2.9)).max() < .1 and k < -60, f"{name}: {c(1.3, 1.4).mean():+.1f} before, {c(1.56, 1.6).min():+.2f} 60 ms after, {c(2.5, 2.6).min():+.2f} a second after; clicks {k:.0f} dB")
y = render(loud, "at=1.5", "dryB3=0", "at=1.51", "dryB3=1", "at=1.6", "dryB3=0", "at=1.7", "dryB3=1", **band); k = db(np.abs(sosfiltfilt(butter(8, 9000, "highpass", fs=SR, output="sos"), y)[int(1.49 * SR):int(1.8 * SR)]).max() / .1)
check(k < -50 and gain(y, 3150, .1)[int(2.5 * SR)] < -8, f"off, on, off, on in quick succession: clicks {k:.0f} dB (a 5 ms attack alone makes -58), and it works again after")

print("fastest attack (15 kHz band, keyed): time to 63 % of the move, ms")
n = SR; key = np.zeros(n); key[SR // 2:] = tone(15000, n - SR // 2, .5)
def rise(a, spec):
    q = session(mix=0, autoGain=0, dryEqOn=1, dryEqFreq3=15000, dryEqQ3=.5, dryEqDynRange3=-18, dryEqDynThresh3=-60, dryEqDynExt3=1, dryEqDynAttack3=a, dryEqDynSpectral3=spec, dryEqDynSens3=100)
    y = np.abs(run(q, np.c_[key * 0 + .1 * np.cos(np.pi * .625 * np.arange(n))] * 1, sc=np.c_[key], block=32)[:, 0]); e = np.array([y[i:i + 16].max() for i in range(0, n - 16)]); g = db(e / .1)
    g = g[SR // 2 - 200:]; end = g[4000:8000].mean(); st = g[:150].mean(); i0 = np.argmax(g < st + .02 * (end - st)); return 1000 * (np.argmax(g < st + .63 * (end - st)) - i0) / SR
for spec, nm in ((0, "dynamic"), (1, "spectral")):
    r = {a: v for a, v in zip((.1, .7, 2, 5, 20), pool.map(lambda a: rise(a, spec), (.1, .7, 2, 5, 20)))}
    check(abs(r[.1] - r[.7]) < .05 and r[.7] < r[5] < r[20], f"{nm}: " + "  ".join(f"knob {k}: {v:.1f}" for k, v in r.items()))

print("cut filters: where they're really 3 dB down")
def corner(sr, t, fc):
    x = np.zeros(sr); x[sr // 4] = .01; k = dict(wetLevel=-60, dryLevel=0, sr=sr); y = render(x, **k, dryEq=1, dryEqV=1, dryB6=1, dryT6=t, dryF6=fc, dryQ6=.7071); y0 = render(x, **k)
    g = db(np.fft.rfft(y) / np.fft.rfft(y0)); f = np.arange(len(g)) * 1.0; m = f < .45 * sr
    return f[m][np.argmin(np.abs(g[m] + 3.01) + (f[m] < fc / 4) * 99)], g[int(fc)]
names = {4: "low cut 12", 5: "low cut 24", 6: "high cut 12", 7: "high cut 24"}
jobs = [(sr, t, fc) for t in names for sr in rates for fc in (100, 1000, 5000, 12000, 16000)]; res = dict(zip(jobs, pool.map(lambda j: corner(*j), jobs)))
for t, nm in names.items():
    e = {j: v for j, v in res.items() if j[1] == t}; w = max(e, key=lambda j: abs(np.log(e[j][0] / j[2]))); d = max(abs(v[1] + 3.01) for v in e.values())
    check(d < .1, f"{nm}: worst corner {e[w][0]:.0f} Hz for a {w[2]} Hz knob at {w[0]} Hz; level at the knob within {d:.2f} dB of -3")

print("soloing an EQ band at either end of the Mix (1 kHz band, level of a 1 kHz tone, dB)")
x = tone(1000, SR * 4, .1); k = dict(drive=0, density=0, dryF2=1000, wetF2=1000, peqMF=1000)
for mix, path, nm in ((100, 1, "Dry at Mix 100 %"), (0, 2, "Wet at Mix 0 %"), (0, 3, "pre EQ at Mix 0 %"), (50, 1, "Dry at Mix 50 %")):
    own = render(x, **k, xmix=0 if path == 1 else 100); y = render(x, **k, xmix=mix, bsPath=path, bsBand=1); a, b = (db(v[SR:].std() * 2 ** .5 / .1) for v in (own, y)); check(abs(a - b) < .5, f"{nm}: {b:+.1f} (that path alone: {a:+.1f})")
p = np.random.default_rng(3).standard_normal(SR * 4) * .05
for mix in (100, 0, 50):
    kw = dict(xmix=mix, auto=1, drive=50, dryEq=1, dryG2=6, wetComp=1, wetIn=12); a = render(p, "at=1.5", **kw); b = render(p, "at=1.5", f"bsPath={2 if mix == 0 else 1}", "bsBand=1", "at=2.5", "bsPath=0", "bsBand=-1", **kw)
    d = db((b - a)[int(2.65 * SR):].std() / a[int(2.65 * SR):].std()); check(d < -30, f"after a solo at Mix {mix} %: back to what it was (difference {d:.0f} dB)")
print("ALL OK" if ok else "FAILURES")
