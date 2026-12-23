"""Old sessions against an older version of the whole plug-in: Audio Unit parameter order, sound, and saving and reloading.
usage: test_compat.py <GlowSession built from the previous release> [GlowSession to test]
(to build it: put this version's plugin/tools/SessionTool.cpp and plugin/CMakeLists.txt into the older source)"""
import subprocess, sys, tempfile, os, itertools, xml.etree.ElementTree as ET, numpy as np, soundfile as sf
from concurrent.futures import ThreadPoolExecutor
OLD = sys.argv[1]; NEW = sys.argv[2] if len(sys.argv) > 2 else "plugin/build-linux/GlowSession_artefacts/Release/GlowSession"
T = tempfile.mkdtemp(); ids = itertools.count(); ok = True; pool = ThreadPoolExecutor(6)
def check(c, m): global ok; ok &= bool(c); print(("  OK    " if c else "  FAIL  ") + m, flush=True)
def tmp(e): return f"{T}/{next(ids)}.{e}"
def go(b, *a): return subprocess.run([b, *map(str, a)], check=True, capture_output=True, text=True).stdout
def save(b, **k): f = tmp("xml"); go(b, "save", f, *[f"{i}={v}" for i, v in k.items()]); return f
def run(b, s, wav, **k): f = tmp("wav"); go(b, "run", s, wav, f, *[f"{i}={v}" for i, v in k.items()]); return sf.read(f, always_2d=True)[0]
def values(f): return {e.get("id"): float(e.get("value")) for e in ET.parse(f).getroot().iter("PARAM")}

print("Audio Unit order (JUCE sorts by version hint, then by the hash of the ID):")
def h(s):
    r = 0
    for c in s: r = (31 * r + ord(c)) & 0xffffffff
    return (r - (1 << 32) if r >> 31 else r) & 0x7fffffff
def order(b): return [i for _, _, i in sorted((int(l.split()[0]), h(l.split()[1]), l.split()[1]) for l in go(b, "params").splitlines())]
a, b = order(OLD), order(NEW)
moved = sum(i >= len(b) or b[i] != p for i, p in enumerate(a)); check(moved == 0, f"{moved} of {len(a)} existing parameters moved ({len(b) - len(a)} new ones after them)")

print("sessions saved by the old version, same audio through both (largest difference; 0 = identical):")
x, sr = sf.read("measure/demo_loop.wav", always_2d=True); x = np.repeat(x[:, :1], 2, 1) if x.shape[1] == 1 else x; x = x[:sr * 4]
st, mo = tmp("wav"), tmp("wav"); sf.write(st, x.astype(np.float32), sr, subtype="FLOAT"); sf.write(mo, x[:, :1].astype(np.float32), sr, subtype="FLOAT")
sets = {f"Iron, Keep Lows, HPF 150, Odd {o / 10:g}": dict(driveType=1, keepLows=1, hpf=150, odd=o, drive=50) for o in (0, 25, 50, 75, 100)}
sets.update({f"Iron, Keep Lows, 36 dB/oct, Mix 60, Odd {o / 10:g}": dict(driveType=1, keepLows=1, hpf=300, hpfSlopeSel=3, odd=o, mix=60, autoGain=0) for o in (10, 90)})
sets.update({f"{n}, Keep Lows, Odd 8": dict(driveType=t, keepLows=1, hpf=150, odd=80) for t, n in ((0, "Tube"), (2, "Tape"), (3, "Diode"))})
sets.update({"default": {}, "both EQs and comps, Mix 50": dict(mix=50, wetEqOn=1, wetEqGain1=6, wetEqGain2=-5, wetEqGain4=8, dryEqOn=1, dryEqGain3=7, dryEqGain4=-9, wetCompOn=1, wetCompInput=15, wetCompRatio=5, wetCompColour=1, dryCompOn=1, dryCompInput=12, dryCompRatio=7, dryCompColour=2, dryCompHpf=1),
             "envelope, pre EQ, Mirror": dict(envAmount=60, preEqOn=1, preEqGain2=6, preEqGain4=-5, preEqLink=1, drive=60, mix=70)})
def null(name, kw):
    s = save(OLD, **kw); return name, max(np.abs(run(OLD, s, w, block=bl) - run(NEW, s, w, block=bl)).max() for w, bl in ((st, 512), (st, 0), (mo, 64)))
for name, d in pool.map(lambda i: null(*i), sets.items()): check(d == 0, f"{name}: {d:g}")

print("saving and reloading:")
for f in sorted(os.listdir("measure/fixtures")):
    one, five = tmp("xml"), tmp("xml"); go(NEW, "xml", f"measure/fixtures/{f}", one, 1); go(NEW, "xml", f"measure/fixtures/{f}", five, 5); v, w = values(one), values(five)
    gone = [i for i in v if i in ("dryLevel", "wetLevel", "hpfSlope") or i.endswith(("Mute", "Solo"))]
    check(v == w and not gone, f"{f}: Mix {v['mix']:.1f} -> {w['mix']:.1f} %, Output {v['output']:+.2f} -> {w['output']:+.2f} dB after 5 saves; {len(gone)} obsolete entries left")
    mid = tmp("xml"); go(OLD, "xml", f"measure/fixtures/{f}", mid, 1); u = tmp("xml"); go(NEW, "xml", mid, u, 1); m, u = values(mid), values(u)
    check(all(abs(m[i] - u[i]) < 1e-5 for i in ("mix", "output", "hpfSlopeSel", "keepLows")), f"{f}, once saved by the old version: opens as it was saved (Mix {m['mix']:.1f} -> {u['mix']:.1f} %, Output {m['output']:+.2f} -> {u['output']:+.2f} dB)")
print("ALL OK" if ok else "FAILURES")
