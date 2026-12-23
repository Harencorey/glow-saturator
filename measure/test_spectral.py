"""Spectral suppressor: finds rings, leaves the rest alone, ignores level and tilt, stays inside its band,
sidechain, smoothness, no latency change, and what it costs the Dry/Wet sum."""
import subprocess, time, numpy as np, soundfile as sf
from scipy.signal import welch, csd, sosfilt, butter
R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"; T = "/tmp/claude-0/ph"; SR = 48000
DRY = dict(wetLevel=-60, dryLevel=0)
def render(x, sc=None, sr=SR, **kw):
    sf.write(f"{T}/s_in.wav", np.asarray(x, np.float32), sr, subtype="FLOAT"); a = [f"{k}={v}" for k, v in kw.items()]
    if sc is not None: sf.write(f"{T}/s_sc.wav", np.asarray(sc, np.float32), sr, subtype="FLOAT"); a.append(f"sc={T}/s_sc.wav")
    subprocess.run([R, f"{T}/s_in.wav", f"{T}/s_out.wav", *a], check=True, capture_output=True); return sf.read(f"{T}/s_out.wav")[0]
ok = True
def check(c, m): global ok; ok &= bool(c); print(("  OK    " if c else "  FAIL  ") + m)
rng = np.random.default_rng(1); N = SR * 8; t = np.arange(N) / SR
w = rng.standard_normal(N); F = np.fft.rfftfreq(N, 1 / SR)
pink = np.fft.irfft(np.fft.rfft(w) / np.sqrt(np.maximum(F, 20)), N); pink *= .05 / pink.std()
def ring(f, db): return 10 ** (db / 20) * np.sin(2 * np.pi * f * t)
def change(x, f, bw=1 / 24, sc=None, **kw):   # gain at f, dB, band on vs off
    a, b = render(x, sc, **DRY), render(x, sc, **DRY, **kw); s = slice(SR * 2, None)
    fr, p0 = welch(a[s], SR, nperseg=16384); _, p1 = welch(b[s], SR, nperseg=16384)
    m = np.abs(np.log2(np.maximum(fr, 1) / f)) < bw; m[np.argmin(abs(fr - f))] = True
    return 10 * np.log10(p1[m].sum() / p0[m].sum())
band = dict(dryEq=1, dryEqV=1, dryF3=3000, dryQ3=.6, dryDR3=-12, dryDS3=1, dryDN3=55, dryDA3=5, dryDL3=100)
x = pink + ring(3150, -30)
c = {f: change(x, f, **band) for f in (1000, 2200, 3150, 4500, 8000)}
print("pink noise with a ring at 3150 Hz, range -12:", "  ".join(f"{k}: {v:+.1f}" for k, v in c.items()))
loud = change(pink + ring(3150, -15), 3150, **band); check(-9 < c[3150] < -4 and loud < -9.5, f"a ring ~13 dB proud loses about half the range, one ~28 dB proud nearly all of it ({c[3150]:+.1f}, {loud:+.1f})"); check(all(abs(v) < 1 for k, v in c.items() if k != 3150), "leaves the rest of the band within 1 dB")
print("ring frequency vs cut (on and between the detectors):", "  ".join(f"{int(f)}: {change(pink + ring(f, -30), f, **band):+.1f}" for f in 2560 * 2 ** (np.arange(5) / 32)))
q = change(x * .03, 3150, **band); check(abs(q - c[3150]) < 1, f"same cut 30 dB quieter ({q:+.1f}): it goes by what sticks out, not by level")
n0 = change(pink, 3000, 1.0, **band); check(abs(n0) < .7, f"plain noise is left alone ({n0:+.2f} dB)")
tilt = np.fft.irfft(np.fft.rfft(pink) / np.maximum(F, 20) ** .75, N); tilt *= .05 / tilt.std(); n1 = change(tilt, 3000, 1.0, **band); check(abs(n1) < .7, f"dark, tilted noise is left alone ({n1:+.2f} dB)")
o = change(pink + ring(200, -25), 200, **band); check(abs(o) < .3, f"ignores a ring outside the band ({o:+.2f} dB)")
print("sensitivity 0 / 25 / 50 / 75 / 100:", "  ".join(f"{change(x, 3150, **{**band, 'dryDN3': s}):+.1f}" for s in (0, 25, 50, 75, 100)), " on the ring;", "  ".join(f"{change(x, 2200, 1/3, **{**band, 'dryDN3': s}):+.1f}" for s in (0, 25, 50, 75, 100)), " next to it")
u = change(x, 3150, **{**band, "dryDR3": 12}); nb = change(x, 2200, **{**band, "dryDR3": 12}); check(4 < u < 12.5 and abs(nb) < 1, f"range above 0 lifts it instead ({u:+.1f} dB, {nb:+.1f} next to it)")
k = change(pink, 3150, sc=pink + ring(3150, -30), **{**band, "dryDX3": 1}); check(k < -6, f"keyed: cuts where the sidechain rings ({k:+.1f} dB)")
k = change(x, 3150, **{**band, "dryDX3": 1}); check(abs(k) < .1, "keyed with nothing routed: does nothing")
gate = ((t % .5) < .25).astype(float); g = ring(3150, -20) * gate + ring(700, -20)
y = render(g, **DRY, **band); hp = sosfilt(butter(8, 9000, "highpass", fs=SR, output="sos"), y)[SR:]; y0 = render(g, **DRY); hp0 = sosfilt(butter(8, 9000, "highpass", fs=SR, output="sos"), y0)[SR:]
r, r0 = (20 * np.log10(np.abs(v).max() / .1) for v in (hp, hp0)); check(r < r0 + 1, f"cuts come and go without clicks (above 9 kHz: {r:.0f} dB, {r0:.0f} without it)")
a, b = render(pink, **DRY), render(pink, **DRY, **{**band, "dryDN3": 0}); lag = np.argmax(np.correlate(b[SR:SR + 4000], a[SR:SR + 4000], "full")) - 3999; check(lag == 0, "no added latency")
print("Dry/Wet blend, spectral band on the wet path only, 50/50, worst case (ring being cut):")
for depth in (-6, -12, -18):
    kw = dict(drive=0, density=0, dryLevel=0, wetEq=1, wetEqV=1, wetF3=3000, wetQ3=.6, wetDR3=depth, wetDS3=1, wetDN3=70, wetDA3=5, wetDL3=100)
    W, D = render(x, solo=1, **kw), render(x, solo=2, **kw); f, pwd = csd(D[SR * 2:], W[SR * 2:], SR, nperseg=4096); _, pw = welch(W[SR * 2:], SR, nperseg=4096); _, pd = welch(D[SR * 2:], SR, nperseg=4096)
    H = pwd / pd; m = (f > 100) & (f < 16000); loss = 20 * np.log10(np.abs(1 + H) / (1 + np.abs(H)))[m]
    print(f"   range {depth}: worst phase {np.degrees(np.abs(np.angle(H[m]))).max():.0f} deg, worst level lost in the sum {loss.min():.2f} dB")
check(loss.min() > -1.0, "the blend loses less than 1 dB anywhere, even at the full 18 dB")
for sr2 in (44100, 96000, 192000):
    t2 = np.arange(sr2 * 4) / sr2; nz = np.random.default_rng(2).standard_normal(len(t2)); f2 = np.fft.rfftfreq(len(t2), 1 / sr2); pk = np.fft.irfft(np.fft.rfft(nz) / np.sqrt(np.maximum(f2, 20)), len(t2)); pk *= .05 / pk.std()
    x2 = pk + 10 ** (-15 / 20) * np.sin(2 * np.pi * 3150 * t2); a, b = render(x2, sr=sr2, **DRY), render(x2, sr=sr2, **DRY, **band)
    e = lambda v: abs(np.mean(v[sr2:] * np.hanning(len(v) - sr2) * np.exp(-2j * np.pi * 3150 * np.arange(len(v) - sr2) / sr2)))
    v = 20 * np.log10(e(b) / e(a)); check(v < -9, f"{sr2} Hz session: strong ring {v:+.1f} dB")
a, b = render(x, block=64, **DRY, **band), render(x, block=512, **DRY, **band); d = np.abs(a - b)[SR // 2:].max(); check(d < 1e-3, f"same at 64 and 512 sample buffers (max diff {d:.1e})")
st = np.c_[pink, pink]; tm = []
for kw in ({}, band, {**band, **{f"dry{k}{b}": v for b, f0 in ((1, 100), (2, 700), (5, 9000)) for k, v in dict(F=f0, DR=-9, DS=1, DN=60, Q=.6, B=1).items() if not (k == "B" and b < 5)}}):
    t0 = time.time(); [render(st, **DRY, **kw) for _ in range(3)]; tm.append((time.time() - t0) / 3)
print(f"CPU, stereo: one band +{100 * (tm[1] - tm[0]) / 8:.1f} % of real time, four bands covering everything +{100 * (tm[2] - tm[0]) / 8:.1f} %")
print("ALL OK" if ok else "FAILURES")
