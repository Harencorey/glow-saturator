"""Dynamic EQ and sidechain: depth, timing, alignment, smoothness, the dry/wet lock, and the kick-ducks-bass case."""
import subprocess, numpy as np, soundfile as sf
R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"; T = "/tmp/claude-0/ph"; SR = 48000
DRY = dict(wetLevel=-60, dryLevel=0)
def render(x, sc=None, sr=SR, **kw):
    sf.write(f"{T}/d_in.wav", np.asarray(x, np.float32), sr, subtype="FLOAT")
    a = [f"{k}={v}" for k, v in kw.items()]
    if sc is not None: sf.write(f"{T}/d_sc.wav", np.asarray(sc, np.float32), sr, subtype="FLOAT"); a.append(f"sc={T}/d_sc.wav")
    subprocess.run([R, f"{T}/d_in.wav", f"{T}/d_out.wav", *a], check=True, capture_output=True); return sf.read(f"{T}/d_out.wav")[0]
def sine(f, db, s=1.0): return 10 ** (db / 20) * np.sin(2 * np.pi * f * np.arange(int(SR * s)) / SR)
def lev(s): return 20 * np.log10(np.sqrt(2 * np.mean(s ** 2)) + 1e-12)
ok = True
def check(c, msg): global ok; ok &= bool(c); print(("  OK    " if c else "  FAIL  ") + msg)
band = dict(dryEq=1, dryEqV=1, dryF2=1000, dryQ2=1, dryDR2=-9, dryDT2=-30, dryDA2=5, dryDL2=120)
print("own signal, 1 kHz band, range -9 dB, threshold -30 dBFS:")
g = {l: lev(render(sine(1000, l), **DRY, **band)[SR // 2:]) - l for l in (-40, -31, -27, -20, -10, 0)}
print("   gain at each level: " + "  ".join(f"{l}: {v:+.1f}" for l, v in g.items()))
check(abs(g[-40]) < .1 and g[0] < -8, "leaves quiet signal alone, reaches the range when loud")
check(abs(lev(render(sine(8000, -6), **DRY, **band)[SR // 2:]) + 6) < 1.0, "ignores loud signal outside the band")
burst = np.zeros(SR * 2); burst[SR // 2: SR] = sine(1000, 0, .5)
y = render(sine(1000, -20, 2), sc=burst, **DRY, **{**band, "dryDX2": 1})
e = np.array([lev(y[i:i + 48]) for i in range(0, len(y) - 48, 48)]) + 20
half = e[990] / 2; on = np.argmax(e[500:] < half); off = np.argmax(e[1000:] > half)
print(f"   keyed by a burst: ducks {e[990]:+.1f} dB, half way down after {on} ms, half way back after {off} ms, {e[400]:+.2f} dB before the burst")
check(abs(e[400]) < .1 and e[990] < -8 and 0 < on < 12, "external key works and starts with the burst, not before it")
from scipy.signal import butter, sosfiltfilt
hp = sosfiltfilt(butter(8, 3000, "highpass", fs=SR, output="sos"), y)
res = lambda a, b: 20 * np.log10(np.abs(hp[int(a * SR):int(b * SR)]).max() / .1)
print(f"   energy above 3 kHz: at the attack {res(.49, .52):.0f} dB, holding {res(.6, .98):.0f} dB, releasing {res(1.02, 1.9):.0f} dB")
check(res(.49, .52) < -30 and res(.6, .98) < -70 and res(1.02, 1.9) < -60, "no zipper noise (the attack itself is a real, fast level change)")
print("comp keyed from the sidechain:")
c = dict(dryComp=1, dryCompV=1, dryExt=1, dryRatio=3, dryAtk=2, dryRel=100)
for inp in (0, 12): print(f"   Input {inp:+d}: quiet key {lev(render(sine(200, -20), sc=sine(60, -60), **DRY, **c, dryIn=inp)[SR // 2:]) + 20:+.2f} dB, loud key {lev(render(sine(200, -20), sc=sine(60, -6), **DRY, **c, dryIn=inp)[SR // 2:]) + 20:+.2f} dB")
check(abs(lev(render(sine(200, -20), sc=sine(60, -60), **DRY, **c, dryIn=12)[SR // 2:]) + 20) < .1, "Input doesn't move the track's own level when keyed")
nosc = render(sine(200, -6), **DRY, **c, dryIn=12); check(abs(lev(nosc[SR // 2:]) + 6) < .1, "nothing routed: no compression")
print("dry/wet lock while a dynamic band moves (300 Hz tone, -12 dB range on wet only, 50/50 Mix):")
gate = np.tile(np.r_[np.ones(4800), np.zeros(7200)], 8) * sine(300, 0, 2)
kw = dict(drive=0, density=0, dryLevel=0, wetEq=1, wetEqV=1, wetF2=300, wetDR2=-12, wetDT2=-40, wetDX2=1, wetDA2=3, wetDL2=60)
w, d, s = (render(sine(300, -24, 2), sc=gate, solo=k, **kw) for k in (1, 2, 0))
z = lambda v: sosfiltfilt(butter(4, 60, fs=SR, output="sos"), (v * np.exp(-2j * np.pi * 300 * np.arange(len(v)) / SR)).real) + 1j * sosfiltfilt(butter(4, 60, fs=SR, output="sos"), (v * np.exp(-2j * np.pi * 300 * np.arange(len(v)) / SR)).imag)
zw, zd = z(w)[9600:-9600], z(d)[9600:-9600]; ph = np.degrees(np.abs(np.angle(zw / zd))).max()
check(ph < 12, f"worst wet/dry phase {ph:.1f} deg, worst sum loss {(20 * np.log10(np.abs(zw + zd) / (np.abs(zw) + np.abs(zd)))).min():.3f} dB")
a, b = (render(np.r_[sine(1000, -20, 1), sine(1000, -5, 1)], block=k, **DRY, **band) for k in (64, 512))
a, b = a[SR // 5:], b[SR // 5:]   # (every version settles its filters differently in the first ~60 ms after loading)
check(np.abs(a - b).max() < 1e-4, f"same result at 64 and 512 sample buffers (max diff {np.abs(a - b).max():.1e})")
print("bands 5-8:"); check(abs(lev(render(sine(5000, -20), **DRY, dryEq=1, dryEqV=1, dryB7=1, dryF7=5000, dryG7=6)[SR // 2:]) + 14) < .1, "band 7 boosts where it should")
# kick ducks bass, the way the factory preset does it
t = np.arange(SR * 4) / SR; bt = t % 0.5
kick = np.sin(2 * np.pi * (50 * bt + 40 * (1 - np.exp(-bt * 40)) / 40 * 3)) * np.exp(-bt * 14) * .8
bass = .25 * (np.sin(2 * np.pi * 55 * t) + .5 * np.sin(2 * np.pi * 110 * t) + .3 * np.sin(2 * np.pi * 220 * t) + .2 * np.sin(2 * np.pi * 440 * t))
P = dict(drive=20, keep=1, auto=1); K = dict(wetEq=1, wetEqV=1, wetLS=0, wetF1=60, wetQ1=.9, wetDR1=-9, wetDT1=-30, wetDA1=2, wetDL1=110, wetDX1=1, wetComp=1, wetCompV=1, wetExt=1, wetIn=-6, wetRatio=1, wetAtk=2, wetRel=110)
u, v = render(bass, sc=kick, **P), render(bass, sc=kick, **P, **K)
sosb = {n: butter(4, f, "bandpass", fs=SR, output="sos") for n, f in (("55 Hz", (40, 70)), ("440 Hz", (350, 550)))}
print("kick ducks bass (duck depth, just after the kick vs just before the next):")
dep = {}
for n, so in sosb.items():
    r = sosfiltfilt(so, v) ; r0 = sosfiltfilt(so, u); f = lambda x, a, b: np.mean([lev(x[int((k * .5 + a) * SR):int((k * .5 + b) * SR)]) for k in range(3, 7)])
    dep[n] = (f(r, .02, .08) - f(r0, .02, .08)) - (f(r, .42, .48) - f(r0, .42, .48)); print(f"   {n}: {dep[n]:+.1f} dB")
check(dep["55 Hz"] < dep["440 Hz"] - 3 and dep["440 Hz"] < -1, "lows duck the most (dynamic EQ), the whole bass ducks a little (comp)")
print("ALL OK" if ok else "FAILURES")
