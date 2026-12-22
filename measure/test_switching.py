"""Switching/automation test: filters and comps switched in and out mid-stream.
For a steady sine through each path (solo wet / solo dry, both processed), checks
  1) clicks: broadband energy away from the sine (above 3x f0, or below f0/3 for high f0),
     peak during switching vs. the steady-state floor. (Phase rotating smoothly at the
     sine's frequency is a legitimate filter change, not a click, so it's not counted.)
  2) phase lock: the wet-vs-dry phase difference at the sine frequency over the whole render,
     including the 20-60 ms transitions."""
import subprocess, numpy as np, soundfile as sf
from scipy.signal import butter, sosfiltfilt

R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"
T = "/tmp/claude-0/ph"
SR = 48000

SCEN = {
    "wet bell on/off + gain jumps": (300, ["wetF2=300", "wetQ2=4", "wetG2=8", "at=0.5", "wetEq=1", "at=1.0", "wetEq=0",
                                          "at=1.5", "wetEq=1", "wetG2=0", "at=2.0", "wetG2=-12", "at=2.5", "wetG2=0"]),
    "dry high shelf + bells on/off": (6000, ["dryF4=5000", "dryG4=-8", "dryG3=6", "dryF3=7000", "dryQ3=3", "at=0.5", "dryEq=1",
                                            "at=1.0", "dryEq=0", "at=1.5", "dryEq=1", "at=2.0", "dryG4=0", "at=2.5", "dryG3=0"]),
    "HPF in/out + sweeps": (150, ["at=0.5", "hpf=20", "at=1.0", "hpf=200", "at=1.5", "hpf=19", "at=2.0", "hpf=400", "at=2.5", "hpf=19"]),
    "pre-EQ + Link, HPF slope, Keep lows": (5000, ["peq=1", "at=0.5", "peqHG=8", "at=1.0", "peqLink=1", "at=1.5", "peqHG=0", "peqMF=4000", "peqMG=-9",
                                                  "at=2.0", "peqLink=0", "at=2.5", "peqMG=0"]),
    "HPF slope 24 -> 6 -> 36 -> 12, Keep lows on/off": (80, ["hpf=150", "keep=1", "at=0.5", "slope=0", "at=1.0", "slope=3", "at=1.5",
                                                             "slope=1", "keep=0", "at=2.0", "slope=0", "at=2.5", "slope=3"]),
    "drive type TUBE -> IRON -> TAPE -> DIODE -> TUBE -> TAPE": (300, ["keep=1", "hpf=100", "at=0.5", "type=1", "at=1.0", "type=2",
                                                               "at=1.5", "type=3", "at=2.0", "type=0", "at=2.5", "type=2"]),
    "Keep lows on/off @ 80 Hz": (80, ["hpf=150", "at=0.5", "keep=1", "at=1.0", "keep=0", "at=1.5", "keep=1", "hpf24=0", "at=2.0", "hpf=19", "at=2.5", "hpf=200"]),
    "comps on/off, Mix moves": (1000, ["wetIn=18", "wetColour=1", "wetMix=50", "dryIn=12", "dryColour=2", "dryMix=30",
                                       "at=0.5", "wetComp=1", "at=1.0", "dryComp=1", "at=1.5", "wetMix=100", "dryMix=0",
                                       "at=2.0", "wetComp=0", "at=2.5", "dryComp=0"]),
    "Mix moves 100 -> 30 -> 70 %": (1000, ["xmix=100", "peq=1", "peqMG=6", "wetEq=1", "wetG2=6", "at=0.5", "xmix=30",
                                          "at=1.0", "xmix=70", "at=1.5", "xmix=45", "at=2.0", "xmix=60"]),
    "band bypass toggles (dbl-click)": (1000, ["wetEq=1", "wetF2=1000", "wetQ2=0.3", "wetG2=10", "dryEq=1", "dryF3=1200",
                                               "dryG3=-9", "dryQ3=4", "at=0.5", "wetB2=0", "at=1.0", "wetB2=1", "at=1.5", "dryB3=0",
                                               "at=2.0", "dryB3=1", "wetB2=0", "at=2.5", "wetB2=1"]),
    "EQ voices CLASSIC -> OPEN -> PUNCH -> PASSIVE -> CLASSIC": (1000, ["wetEq=1", "wetF2=1000", "wetG2=9", "wetG1=8", "wetG4=6", "dryEq=1", "dryG3=-8", "at=0.5", "wetEqV=1", "dryEqV=3",
                                                        "at=1.0", "wetEqV=2", "at=1.5", "wetEqV=3", "dryEqV=2", "at=2.0", "wetEqV=0", "at=2.5", "wetEqV=3"]),
    "comp voices + ratios, clean": (1000, ["wetComp=1", "wetIn=18", "dryComp=1", "dryIn=12", "wetAuto=1", "at=0.5", "wetCompV=1", "at=1.0", "wetRatio=5",
                                           "at=1.5", "wetRatio=7", "dryCompV=1", "at=2.0", "wetRatio=1", "at=2.5", "wetCompV=0"]),
    "magnetic memory on/off": (200, ["type=2", "drive=60", "at=0.5", "mem=1", "at=1.0", "mem=0", "at=1.5", "type=1", "at=2.0", "mem=1", "at=2.5", "mem=0"]),
    "order swaps with EQ + comps on": (1000, ["wetEq=1", "wetG3=6", "wetF3=1000", "dryEq=1", "dryG2=-6", "dryF2=900",
                                              "wetComp=1", "wetIn=12", "dryComp=1", "dryIn=12",
                                              "at=0.5", "wetOrder=1", "at=1.0", "dryOrder=1", "at=1.5", "wetOrder=0",
                                              "at=2.0", "dryOrder=0"]),
}


def render(x, args):
    sf.write(f"{T}/sw_in.wav", np.stack([x, x], 1).astype(np.float32), SR, subtype="FLOAT")
    subprocess.run([R, f"{T}/sw_in.wav", f"{T}/sw_out.wav", *args], check=True, capture_output=True)
    return sf.read(f"{T}/sw_out.wav")[0][:, 0]


def demod(y, f0):
    t = np.arange(len(y)) / SR
    sos = butter(4, 40, fs=SR, output="sos")
    z = y * np.exp(-2j * np.pi * f0 * t) * 2
    zl = sosfiltfilt(sos, z.real) + 1j * sosfiltfilt(sos, z.imag)
    if f0 <= 2000: sos2 = butter(8, 3 * f0, "highpass", fs=SR, output="sos")
    else:          sos2 = butter(8, f0 / 3, "lowpass", fs=SR, output="sos")
    return zl, sosfiltfilt(sos2, y)


worst_click, worst_phase, worst_loss = -999, 0, 0
for name, (f0, args) in SCEN.items():
    t = np.arange(SR * 3) / SR
    x = 10 ** (-24 / 20) * np.sin(2 * np.pi * f0 * t)
    base = ["drive=0", "density=0", "dryLevel=0"]
    w = render(x, base + ["solo=1"] + args)
    d = render(x, base + ["solo=2"] + args)
    zw, rw = demod(w, f0)
    zd, rd = demod(d, f0)
    core = slice(int(0.2 * SR), int(2.9 * SR))   # skip the demod filter's edges
    amp = 10 ** (-24 / 20)
    rep = []
    for lab, r in (("wet", rw), ("dry", rd)):
        floor = 20 * np.log10(np.percentile(np.abs(r[core]), 50) / amp + 1e-12)
        peak = 20 * np.log10(np.max(np.abs(r[core])) / amp + 1e-12)
        worst_click = max(worst_click, peak)
        rep.append(f"{lab} residual peak {peak:6.1f} dB (floor {floor:6.1f})")
    # phase is only meaningful where both paths carry the tone (a band centre passes through
    # zero for a moment while it switches - on both paths at once)
    ok = (np.abs(zw[core]) > 0.1 * np.median(np.abs(zw[core]))) & (np.abs(zd[core]) > 0.1 * np.median(np.abs(zd[core])))
    dphi = np.degrees(np.angle(zw[core][ok] / zd[core][ok]))
    worst_phase = max(worst_phase, np.max(np.abs(dphi)))
    # what matters: how much the actual wet+dry sum falls short of a perfect in-phase sum
    # (only where both paths carry the tone - at a band centre's momentary zero both paths are
    # silent together, so there's nothing to lose)
    a, b = zw[core][ok], zd[core][ok]
    loss = 20 * np.log10(np.abs(a + b) / (np.abs(a) + np.abs(b) + 1e-15))
    worst_loss = min(worst_loss, loss.min())
    print(f"{name:32s} @{f0:5d} Hz  phase max {np.max(np.abs(dphi)):5.2f} deg, sum loss worst {loss.min():6.3f} dB | " + " | ".join(rep))
print(f"\nworst click residual {worst_click:.1f} dB re. signal; worst wet/dry phase {worst_phase:.2f} deg; "
      f"worst parallel-sum loss at any moment {worst_loss:.3f} dB")
