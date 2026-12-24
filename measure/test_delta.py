"""DELTA button: the output minus the clean input, lined up in time and phase.
Checks that it really is that, that nothing is left when Glow does nothing, that the buffer size
doesn't matter and that switching it is click-free. Also prints how loud Delta is at common settings.
Also here: the added pre-sat EQ bands (response, MIRROR undoing them, dry/wet phase lock)."""
import os, subprocess, sys, numpy as np, soundfile as sf
from scipy.signal import csd, welch

R = "plugin/build-linux/GlowRender_artefacts/Release/GlowRender"
T = "/tmp/claude-0/ph"
os.makedirs(T, exist_ok=True)
bad = 0


def check(ok, text):
    global bad
    bad += not ok
    print(f"  {'OK  ' if ok else 'FAIL'}  {text}")


def render(src, *args, **kw):
    out = f"{T}/delta_out.wav"
    subprocess.run([R, src, out, *args, *[f"{k}={v}" for k, v in kw.items()]], check=True, capture_output=True)
    return sf.read(out)[0]


def db(x):
    return 20 * np.log10(np.sqrt(np.mean(np.square(x))) + 1e-12)


def low(x):
    """What is below 0.4 x the sample rate (17.6 kHz at 44.1). Above about 0.44 x the EQ / comp strips' own
    filters roll off a little and Delta's reference doesn't, so a trace of the very top is always left."""
    X = np.fft.rfft(x, axis=0)
    X[int(0.4 * 2 * len(X)):] = 0
    return np.fft.irfft(X, len(x), axis=0)


rng = np.random.default_rng(5)
for sr in [int(a) for a in sys.argv[1:]] or (44100, 48000, 96000):
    print(f"{sr} Hz")
    t = np.arange(4 * sr) / sr
    x = 0.08 * rng.standard_normal((len(t), 2)) + 0.15 * np.sin(2 * np.pi * 110 * t)[:, None]
    src = f"{T}/delta_in.wav"
    sf.write(src, x, sr, subtype="FLOAT")
    x = sf.read(src)[0]
    s = slice(sr, None)
    ref = db(x[s])

    idle = db(low(render(src, xmix=0, auto=0, delta=1))[s]) - ref
    check(idle < -55, f"Mix 0 %, nothing on: next to silence ({idle:.0f} dB)")
    idle = db(low(render(src, xmix=0, auto=0, inDb=6, out=-6, delta=1))[s]) - ref
    check(idle < -55, f"  the same with Input +6 / Output -6 ({idle:.0f} dB)")

    # the clean path on its own, as Glow runs it (its phase turns a little; that isn't a change you hear)
    base = dict(drive=40, auto=0)
    clean = render(src, solo=2, xmix=0, **base)
    e = db(low(render(src, delta=1, xmix=100, **base) - (render(src, xmix=100, **base) - clean))[s]) - ref
    check(e < -55, f"Mix 100 %: Delta = output minus the clean sound ({e:.0f} dB)")
    base = dict(drive=40, xmix=50, auto=0, hpf=120, keep=0, peq=1, peqMG=6, preF1=300, preG1=-5, preB1=1)
    clean = 2 * render(src, solo=2, **base)
    e = db(low(render(src, delta=1, **base) - (render(src, **base) - clean))[s]) - ref
    check(e < -55, f"Mix 50 % with filters: the same ({e:.0f} dB)")

    a = render(src, delta=1, block=512, **base); b = render(src, delta=1, block=64, **base)
    check(db((a - b)[s]) - ref < -60, f"buffer 64 against 512 ({db((a - b)[s]) - ref:.0f} dB)")

    # switching: no step larger than the audio itself makes (a smooth tone, so a click would stand out)
    tone = f"{T}/delta_tone.wav"
    sf.write(tone, np.repeat(0.3 * np.sin(2 * np.pi * 100 * t)[:, None], 2, 1), sr, subtype="FLOAT")
    y = render(tone, "drive=40", "auto=0", "at=1.5", "delta=1", "at=2.5", "delta=0")
    d2 = np.abs(np.diff(y[:, 0], 2))
    steady = d2[int(1.0 * sr):int(1.4 * sr)].max(); switch = d2[int(1.45 * sr):int(2.7 * sr)].max()
    check(switch < 2.0 * steady, f"switching on and off is click-free (sharpest corner {switch / steady:.2f} x the steady tone's)")
    n = render(tone, "drive=40", "auto=0")
    check(np.abs(y[int(2.7 * sr):] - n[int(2.7 * sr):]).max() == 0, "  and after switching off the sound is exactly the normal one")

    # added pre-sat bands, wet path only at low level
    quiet = f"{T}/delta_quiet.wav"
    q = 1e-3 * rng.standard_normal((len(t), 2)); sf.write(quiet, q, sr, subtype="FLOAT"); q = sf.read(quiet)[0]
    flat = dict(drive=0, density=0, xmix=100, auto=0, hpf=0)
    bands = dict(peq=1, preB1=1, preF1=200, preG1=6, preQ1=1, preB3=1, preF3=1000, preG3=-8, preQ3=3, preB8=1, preF8=5000, preG8=5, preQ8=2)

    def tf(u, v):
        f, p = csd(u[:, 0], v[:, 0], sr, nperseg=8192)
        return f, p / welch(u[:, 0], sr, nperseg=8192)[1]

    y0 = render(quiet, **flat); f, h = tf(y0, render(quiet, **flat, **bands))
    at = [float(20 * np.log10(abs(h[np.argmin(abs(f - z))]))) for z in (200, 1000, 5000)]
    check(max(abs(a - b) for a, b in zip(at, (6, -8, 5))) < 0.7, "added bands do what they say: " + ", ".join(f"{a:+.1f} dB" for a in at))
    f, h = tf(y0, render(quiet, **flat, **bands, peqLink=1))
    r = 20 * np.log10(abs(h[(f > 40) & (f < 16000)]))
    check(np.abs(r).max() < 0.3, f"MIRROR undoes them after the tubes (largest error {np.abs(r).max():.2f} dB)")
    def lvl(**kw):
        h = tf(y0, render(quiet, **flat, **bands, **kw))[1]
        return [float(20 * np.log10(abs(h[np.argmin(abs(f - z))]) + 1e-9)) for z in (100, 1000, 8000)]
    so, mu = lvl(bsPath=3, bsBand=2), lvl(muPath=3, muMask=4)
    check(so[1] > max(so[0], so[2]) + 6, "Solo on the added 1 kHz band: 100 Hz / 1 kHz / 8 kHz at " + " / ".join(f"{a:+.0f}" for a in so) + " dB")
    check(mu[1] < min(mu[0], mu[2]) - 12, "Mute on it: " + " / ".join(f"{a:+.0f}" for a in mu) + " dB")
    lock = dict(flat, xmix=50)
    f, h = tf(render(quiet, solo=2, **lock, **bands), render(quiet, solo=1, **lock, **bands))
    ph = np.degrees(np.abs(np.angle(h[(f > 60) & (f < 12000)]))).max()
    check(ph < 5, f"dry and wet stay phase-locked with them on (worst {ph:.1f} deg)")

if os.path.exists("measure/demo_loop.wav"):
    print("how loud Delta is against the input, on the demo loop (information, not a test):")
    x, sr = sf.read("measure/demo_loop.wav")
    for name, kw in {"default knobs, Auto Gain on": dict(auto=1), "same, no high-pass": dict(auto=1, hpf=0), "Drive 60, Auto Gain on": dict(auto=1, drive=60),
                     "Drive 60, Auto Gain off": dict(auto=0, drive=60), "Mix 30 %, Auto Gain on": dict(auto=1, xmix=30)}.items():
        kw = {"xmix": 100, **kw}
        print(f"        {name}: {db(render('measure/demo_loop.wav', delta=1, **kw)[sr:]) - db(x[sr:]):+.1f} dB")
print("ALL OK" if not bad else f"{bad} FAILED")
sys.exit(bad > 0)
