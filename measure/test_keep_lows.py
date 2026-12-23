"""Keep Lows must bring the lows back at the same level as the driven path, for every drive type and Odd setting.
(Loud material leans a little lows-heavy at high Odd on Tube, Tape and Diode: the driven part is squashed, the clean lows aren't.)
Balance = lows (40-150 Hz) against highs (2-8 kHz), compared with the input. 0 dB = untouched."""
import subprocess, numpy as np, soundfile as sf
from scipy.signal import welch
R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"; T = "/tmp/claude-0/ph"
x, sr = sf.read("measure/demo_loop.wav", always_2d=True); x = np.tile(x, (3, 1)); n = len(x) // 3; ok = True
def ren(x, **k):
    sf.write(f"{T}/k.wav", x.astype(np.float32), sr, subtype="FLOAT")
    subprocess.run([R, f"{T}/k.wav", f"{T}/ko.wav", *[f"{a}={b}" for a, b in k.items()]], check=True, capture_output=True); return sf.read(f"{T}/ko.wav", always_2d=True)[0][n:]
def bal(y):
    f, p = welch(y[:, 0], sr, nperseg=8192); b = lambda lo, hi: 10 * np.log10(p[(f >= lo) & (f < hi)].sum()); return b(40, 150) - b(2000, 8000)
base = dict(drive=25, density=50, even=0, slope=2, auto=1, xmix=100, keep=1)
for lvl, name, lim in ((-1, "loud", {0: 5.5, 1: 1.5, 2: 5.5, 3: 5.5}), (-50, "quiet", {t: 1.0 for t in range(4)})):
    y = x * 10 ** (lvl / 20) / np.abs(x).max(); ref = bal(y[n:])
    for ty, tn in enumerate(("TUBE", "IRON", "TAPE", "DIODE")):
        for mem in ((0, 1) if ty in (1, 2) else (0,)):
            for hz in ((120, 395, 1000) if lvl > -10 else (395,)):
                v = [bal(ren(y, type=ty, mem=mem, hpf=hz, odd=o, **base)) - ref for o in (0, 25, 50, 75, 100)]
                good = max(map(abs, v)) < lim[ty]; ok &= good
                print(f"  {name:5s} {tn:5s} mem {mem} HP {hz:4d}  Odd 0 / 2.5 / 5 / 7.5 / 10: " + " ".join(f"{a:+5.1f}" for a in v) + ("  OK" if good else "  FAIL"))
print("ALL OK" if ok else "FAILURES")
