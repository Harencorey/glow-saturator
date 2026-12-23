#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Biquad.h"

// Phase-coherent EQ: every user filter is built so its phase is EXACTLY that of a plain
// all-pass. The other path runs that all-pass (flat magnitude), so Dry and Wet always
// arrive with identical phase at the sum, whatever either path's EQ is doing.
//
// How: take a normal RBJ bell/shelf/high-pass P = B(z)/A(z), designed at HALF the gain.
// Run it twice: once as is, once with its numerator coefficients reversed (b2,b1,b0).
// The reversed copy has the same magnitude but mirrored phase, so the pair gives
//     |P|^2  (the full gain, a normal-looking bell/shelf)  x  AP  (all-pass from A(z)).
// The other path gets that AP: (a2,a1,1)/(1,a1,a2). Same phase, to rounding error.
// For the high-pass the pair is a Butterworth squared = Linkwitz-Riley 24 dB/oct.
// The 12 dB/oct high-pass uses a 1st-order high-pass times a matching 1st-order all-pass as
// the prototype: its pair is the 1st-order magnitude squared (12 dB/oct) with a 2nd-order
// all-pass phase, so it crossfades in and out the same way the 24 dB one does.
// The 36 dB/oct high-pass is two stages in series, a 2nd-order Butterworth at Q = 1 and the
// 1st-order prototype above, at one corner: together a 3rd-order Butterworth, so the pair is
// its square (a Linkwitz-Riley 36 dB/oct), phase-locked the same way.
// The 6 dB/oct high-pass is a plain 1st-order filter. Its square would be 12 dB/oct, so it
// can't use the trick; it runs as an ordinary filter (no all-pass twin on the other path).
// A 1st-order high-pass leads by at most 90 degrees, so a blend never cancels; and Keep lows
// is still exact, because x - HP1(x) is the matching 1st-order low-pass.
//
// Analog equivalent: it's how a Linkwitz-Riley crossover's two halves stay in phase -
// the "missing" phase gets put on the other path instead of being left as a mismatch.
//
// Switching: bands fade in/out by sweeping their Q to 10000x (a bell that narrow is
// effectively gone), and the high-pass crossfades. Both paths follow the same per-32-
// sample plan, so they stay locked even while things move.
namespace Coherent
{
    enum class Kind { peak, lowShelf, highShelf, highPass, highPass12, highPass6, highPass36a, highPass36b,
                      tilt, lowCut12, lowCut24, highCut24, highCut12, notch, bandPass };   // EQ band types
    inline bool isHighPass (Kind k)
    {
        return k == Kind::highPass || k == Kind::highPass12 || k == Kind::highPass6 || k == Kind::highPass36a || k == Kind::highPass36b || k == Kind::lowCut12 || k == Kind::lowCut24;
    }
    // filters without a gain: they switch in and out by crossfading, not by gain
    inline bool isCut (Kind k) { return isHighPass (k) || k == Kind::highCut24 || k == Kind::highCut12 || k == Kind::notch || k == Kind::bandPass; }
    // resonance of the 24 dB cuts: the pair squares the prototype, so Q 0.71 = flat, Q 2 = +9 dB at the corner
    inline double cutQ (double q) { return 0.70710678 * std::sqrt (juce::jlimit (0.1, 10.0, q) / 0.70710678); }
    // corner shifts: the knob frequency is the -3 dB point of the finished (squared) response
    static constexpr double kLr4Shift = 1.24650, kLr2Shift = 1.55377, kLr6Shift = 1.15829;
    // The EQ band cuts apply that shift where the digital filter really puts its corner (tan of the
    // frequency), so the knob stays the -3 dB point all the way up. Shifting in plain Hz is only right low
    // down: a 12 kHz cut at 48 kHz landed at 16 kHz. (The HPF knob stops at 1 kHz and keeps the plain shift.)
    inline double warpedShift (double fc, double ratio, double sr)
    {
        constexpr double pi = juce::MathConstants<double>::pi;
        return sr / pi * std::atan (ratio * std::tan (pi * fc / sr));
    }

    // 1st-order high-pass at fc (bilinear), as a biquad with b2 = a2 = 0
    inline void firstOrderHp (double fc, double sr, double& h0, double& a)
    {
        const double kk = std::tan (juce::MathConstants<double>::pi * juce::jmin (0.45 * sr, fc) / sr);
        h0 = 1.0 / (1.0 + kk);
        a = (kk - 1.0) / (kk + 1.0);
    }
    // 1st-order HP x the 1st-order all-pass with the same pole
    inline void hpTimesAp (double fc, double sr, double* c)
    {
        double h0 = 0, a = 0;
        firstOrderHp (fc, sr, h0, a);
        const double h1 = -h0;
        c[0] = h0 * a; c[1] = h0 + h1 * a; c[2] = h1; c[3] = 2.0 * a; c[4] = a * a;
    }

    struct Coeffs { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };

    inline Coeffs designFull (Kind k, double fc, double gainDb, double q, double sr);

    // The half-gain prototype P(z).
    inline Coeffs designHalf (Kind k, double fc, double gainDb, double q, double sr)
    {
        Biquad f;
        fc = juce::jlimit (5.0, 0.45 * sr, fc);
        switch (k)
        {
            case Kind::peak:      f.setPeak (fc, 0.5 * gainDb, q, sr); break;
            case Kind::lowShelf:  f.setLowShelf (fc, 0.5 * gainDb, q, sr); break;
            case Kind::highShelf: f.setHighShelf (fc, 0.5 * gainDb, q, sr); break;
            // LR4: -6 dB at its corner; shifted up so the knob frequency is the -3 dB point
            case Kind::highPass:  f.setHighPass (juce::jmin (0.45 * sr, fc / 1.24650), 0.70710678, sr); break;
            case Kind::highPass12:
            case Kind::highPass36b:
            {
                // 1st-order HP (shifted so the knob is the -3 dB point of the squared result) x the
                // 1st-order all-pass with the same pole
                double c[5];
                hpTimesAp (fc / (k == Kind::highPass12 ? kLr2Shift : kLr6Shift), sr, c);
                return { c[0], c[1], c[2], c[3], c[4] };
            }
            case Kind::lowCut12:
            {
                double c[5];
                hpTimesAp (warpedShift (fc, 1.0 / kLr2Shift, sr), sr, c);
                return { c[0], c[1], c[2], c[3], c[4] };
            }
            case Kind::highPass36a: f.setHighPass (juce::jmin (0.45 * sr, fc / kLr6Shift), 1.0, sr); break;
            case Kind::lowCut24:    f.setHighPass (warpedShift (fc, 1.0 / kLr4Shift, sr), cutQ (q), sr); break;
            case Kind::highCut24:   f.setLowPass (warpedShift (fc, kLr4Shift, sr), cutQ (q), sr); break;
            case Kind::highCut12:
            {
                // 1st-order low-pass x the 1st-order all-pass with the same pole
                const double kk = kLr2Shift * std::tan (juce::MathConstants<double>::pi * fc / sr);
                const double l = kk / (1.0 + kk), a = (kk - 1.0) / (kk + 1.0);
                return { l * a, l * (1.0 + a), l, 2.0 * a, a * a };
            }
            // (the pair squares these too: Q is corrected so the knob is the finished -3 dB width)
            case Kind::notch:
            {
                Biquad b; b.setBandPass (fc, 1.5538 * q, sr);   // 1 - band-pass
                return { 1.0 - b.b0, b.a1 - b.b1, b.a2 - b.b2, b.a1, b.a2 };
            }
            case Kind::bandPass:    f.setBandPass (fc, 0.6436 * q, sr); break;
            case Kind::tilt:
            {
                // everything above the corner up by the gain, everything below down by it
                f.setHighShelf (fc, gainDb, q, sr);
                const double flat = std::pow (10.0, -0.5 * gainDb / 20.0);
                return { f.b0 * flat, f.b1 * flat, f.b2 * flat, f.a1, f.a2 };
            }
            case Kind::highPass6:   return designFull (k, fc, gainDb, q, sr);   // not used phase-locked
        }
        return { f.b0, f.b1, f.b2, f.a1, f.a2 };
    }

    // The ordinary (minimum-phase) filter at the full gain: used whenever phase-locking to the
    // other path isn't needed (it's audibly tighter: e.g. ~1 ms vs ~5 ms of low-end delay for a
    // 100 Hz shelf). RBJ shelves/bells at +g and -g are exact inverses, phase included.
    inline Coeffs designFull (Kind k, double fc, double gainDb, double q, double sr)
    {
        Biquad f;
        fc = juce::jlimit (5.0, 0.45 * sr, fc);
        switch (k)
        {
            case Kind::peak:      f.setPeak (fc, gainDb, q, sr); break;
            case Kind::lowShelf:  f.setLowShelf (fc, gainDb, q, sr); break;
            case Kind::highShelf: f.setHighShelf (fc, gainDb, q, sr); break;
            case Kind::highPass6:
            {
                double h0 = 0, a = 0;
                firstOrderHp (fc, sr, h0, a);
                return { h0, -h0, 0.0, a, 0.0 };
            }
            case Kind::highPass:
            case Kind::highPass12:
            case Kind::highPass36a:
            case Kind::highPass36b:
            case Kind::lowCut12:
            case Kind::lowCut24:
            case Kind::highCut24:
            case Kind::highCut12:
            case Kind::notch:
            case Kind::bandPass:    f.setIdentity(); break;   // these are always phase-locked
            case Kind::tilt:        return designHalf (k, fc, 2.0 * gainDb, q, sr);
        }
        return { f.b0, f.b1, f.b2, f.a1, f.a2 };
    }

    //==========================================================================
    // Analog-matched bells and shelves (after M. Vicanek, "Matched Second Order Digital Filters").
    // The RBJ designs above squeeze everything towards Nyquist: at 48 kHz a 12 kHz bell comes out
    // narrow and lopsided and a high shelf never opens up the way the analog one does. These take
    // the analog poles directly and solve the zeros so the magnitude is exactly the analog
    // circuit's at DC, at the band's frequency and at Nyquist.
    // Cuts are the exact inverse of the same boost. The phase-lock trick needs nothing special
    // from the numerator, so it works on these unchanged.
    inline Coeffs designMatched (Kind k, double fc, double gainDb, double q, double sr)
    {
        if (k == Kind::tilt)
        {
            auto c = designMatched (Kind::highShelf, fc, 2.0 * gainDb, q, sr);
            const double flat = std::pow (10.0, -gainDb / 20.0);
            c.b0 *= flat; c.b1 *= flat; c.b2 *= flat;
            return c;
        }
        if (k == Kind::highShelf)
        {
            // A high shelf is the same low shelf turned the other way up, plus a flat gain (exactly so
            // in the analog circuit). Designing it directly puts its poles above the corner, past
            // Nyquist for high corners, and the inverted cut then blows up. The low shelf's sit below it.
            auto c = designMatched (Kind::lowShelf, fc, -gainDb, q, sr);
            const double flat = std::pow (10.0, gainDb / 20.0);
            c.b0 *= flat; c.b1 *= flat; c.b2 *= flat;
            return c;
        }
        const double g = std::abs (gainDb);
        fc = juce::jlimit (5.0, 0.45 * sr, fc);
        const double w0 = 2.0 * juce::MathConstants<double>::pi * fc / sr;
        const double A = std::pow (10.0, g / 40.0), rA = std::sqrt (A);
        // analog prototype (corner at 1 rad/s): numerator n0 + n1 s + n2 s^2, denominator d0 + d1 s + d2 s^2
        double n0 = 1, n1 = 0, n2 = 1, d0 = 1, d1 = 0, d2 = 1;
        if (k == Kind::peak)           { n1 = A / q; d1 = 1.0 / (A * q); }
        else                           { n0 = A * A; n1 = A * rA / q; n2 = A; d0 = 1; d1 = rA / q; d2 = A; }   // low shelf

        const double wn = std::sqrt (d0 / d2) * w0, zeta = d1 / (2.0 * std::sqrt (d0 * d2));
        const double r = std::exp (-zeta * wn);
        const double a1 = zeta <= 1.0 ? -2.0 * r * std::cos (std::sqrt (1.0 - zeta * zeta) * wn)
                                      : -2.0 * r * std::cosh (std::sqrt (zeta * zeta - 1.0) * wn);
        const double a2 = r * r;
        double b0 = 1.0, b1 = a1, b2 = a2;
        if (g >= 1.0e-6)
        {
            auto mag2 = [&] (double w)
            {
                const double nr = n0 - n2 * w * w, ni = n1 * w, dr = d0 - d2 * w * w, di = d1 * w;
                return (nr * nr + ni * ni) / (dr * dr + di * di);
            };
            auto sq = [] (double x) { return x * x; };
            const double p1 = sq (std::sin (0.5 * w0)), p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
            const double A0 = sq (1.0 + a1 + a2), A1 = sq (1.0 - a1 + a2), A2 = -4.0 * a2;
            const double B0 = mag2 (0.0) * A0, B1 = mag2 (juce::MathConstants<double>::pi / w0) * A1;
            const double B2 = (mag2 (1.0) * (A0 * p0 + A1 * p1 + A2 * p2) - B0 * p0 - B1 * p1) / p2;
            const double sB0 = std::sqrt (B0), sB1 = std::sqrt (B1), W = 0.5 * (sB0 + sB1);
            b0 = 0.5 * (W + std::sqrt (juce::jmax (0.0, W * W + B2)));
            b1 = 0.5 * (sB0 - sB1);
            b2 = -B2 / (4.0 * b0);
        }
        if (gainDb >= 0.0) return { b0, b1, b2, a1, a2 };
        return { 1.0 / b0, a1 / b0, a2 / b0, b1 / b0, b2 / b0 };   // cut = the boost, inverted
    }

    // Magnitude of the full filter in dB (= 2x the prototype), for drawing curves.
    inline double magDb (const Coeffs& c, double freq, double sr)
    {
        const std::complex<double> z = std::polar (1.0, -2.0 * juce::MathConstants<double>::pi * freq / sr);
        const auto num = c.b0 + c.b1 * z + c.b2 * z * z;
        const auto den = 1.0 + c.a1 * z + c.a2 * z * z;
        return 40.0 * std::log10 (std::abs (num / den) + 1.0e-12);
    }

    inline void load (Biquad& f, double b0, double b1, double b2, double a1, double a2) noexcept
    {
        f.b0 = b0; f.b1 = b1; f.b2 = b2; f.a1 = a1; f.a2 = a2;
    }

    //==========================================================================
    // One controllable filter: owns the glides and the on/off logic, and produces a plan
    // (coefficients per 32-sample segment) that both paths read.
    class Stage
    {
    public:
        static constexpr int kSeg = 32;

        struct Seg
        {
            Coeffs c, cMin;   // phase-locked prototype; ordinary full-gain filter
            float k0 = 1.0f, k1 = 1.0f;   // 1 = phase-locked, 0 = ordinary; ramps (50 ms) when it changes
            bool active = false, fresh = false;   // fresh: filter starts here, clear its state
            float m0 = 1.0f, m1 = 1.0f;   // crossfade amount: filter in (1) or out (0), ramps when switching
        };

        void prepare (double sampleRate, int maxBlock, Kind k)
        {
            sr = sampleRate;
            kind = k;
            segs.assign ((size_t) (maxBlock / kSeg + 2), Seg {});
            numSegs = 0;
            const double segSec = kSeg / sr;
            aGlide = std::exp (-segSec / 0.03);          // ~30 ms glides
            dE = (float) (kMaxE * segSec / 0.03);         // Q sweep over 30 ms
            dEn = (float) (segSec / 0.03);                // enable ramp 30 ms
            dM = (float) (segSec / 0.02);                 // high-pass crossfade 20 ms
            dK = (float) (segSec / 0.05);                 // phase-locked <-> ordinary: 50 ms
            snapNext();
        }

        // Next plan() jumps straight to the target (session load, transport reset).
        void snapNext() { snap = true; }

        void setKind (Kind k) { kind = k; }
        bool idle() const { return snap || ! active; }   // nothing running: safe to become another kind
        void setMatched (bool on) { matched = on; }   // analog-matched designs (glides over, 30 ms)
        Kind getKind() const { return kind; }

        // Build this block's plan. For the high-pass, 'gainDb' is ignored and 'enabled'
        // means the knob is above Off.
        // coherent: the other path is audible, so phase-lock (else use the ordinary filter)
        // dyn: dynamic EQ, an extra gain in dB for each segment (nullptr = a static band)
        void plan (bool enabled, float freq, float gainDb, float q, int n, bool coherent = true, const float* dyn = nullptr)
        {
            if (isCut (kind)) coherent = kind != Kind::highPass6;   // 6 dB/oct: always the ordinary filter
            numSegs = (n + kSeg - 1) / kSeg;
            const double tf = juce::jlimit (5.0, 0.45 * sr, (double) freq);
            const double tq = juce::jmax (0.1, (double) q);
            const double tg = isCut (kind) ? 0.0 : (double) gainDb;
            const bool need = isCut (kind) ? enabled : (enabled && (std::abs (tg) >= 0.01 || dyn != nullptr));

            bool snapped = false;
            if (snap)
            {
                snap = false; snapped = true;
                curF = tf; curQ = tq; curG = tg;
                active = need; e = 0.0f; en = need ? 1.0f : 0.0f; m = need ? 1.0f : 0.0f;
                kc = coherent ? 1.0f : 0.0f;
                mt = matched ? 1.0f : 0.0f;
                gDyn = 0.0;
                dirty = true;
            }

            for (int s = 0; s < numSegs; ++s)
            {
                auto& seg = segs[(size_t) s];
                seg.fresh = snapped && s == 0;   // jumped to a new setting: start from clean state
                seg.k0 = kc;
                kc = coherent ? juce::jmin (1.0f, kc + dK) : juce::jmax (0.0f, kc - dK);
                seg.k1 = kc;
                const double pf = curF, pq = curQ, pg = curG;
                const float pe = e, pen = en, pmt = mt;
                const double pd = gDyn;
                gDyn = dyn != nullptr ? (double) dyn[s] : 0.0;
                mt = matched ? juce::jmin (1.0f, mt + dEn) : juce::jmax (0.0f, mt - dEn);
                // HPF switching off: glide down to the bottom first, crossfade out down there
                const double tfe = (isCut (kind) && ! need) ? offHz (tf) : tf;
                curF = std::exp (aGlide * std::log (curF) + (1.0 - aGlide) * std::log (tfe));
                curQ = aGlide * curQ + (1.0 - aGlide) * tq;
                curG = aGlide * curG + (1.0 - aGlide) * tg;
                if (std::abs (curG - tg) < 1.0e-4) curG = tg;
                if (std::abs (curF - tfe) < 1.0e-6 * tfe) curF = tfe;
                if (std::abs (curQ - tq) < 1.0e-6) curQ = tq;

                if (isCut (kind))
                {
                    // crossfades in/out only at the very bottom of its range (where it's nearly
                    // transparent): switching on, it starts at 10 Hz and glides up to the knob
                    seg.m0 = m;
                    if (need)
                    {
                        if (! active) { active = true; seg.fresh = true; m = 0.0f; seg.m0 = 0.0f; curF = offHz (tf); curQ = tq; }
                        m = juce::jmin (1.0f, m + dM);
                    }
                    else if (active && std::abs (std::log (curF / offHz (tf))) < 0.049) m = juce::jmax (0.0f, m - dM);
                    seg.m1 = m;
                    seg.active = active;
                    if (active && ! need && m <= 0.0f) active = false;   // from the next segment on
                }
                else
                {
                    // fade in: Q sweeps from 10^4 x down to the setting with the band at 0 dB (a pure
                    // all-pass, identical on both paths), THEN the gain fades in. Fade out: the reverse.
                    // (Sequenced because a shelf at huge Q with any gain is a big resonance.)
                    seg.m0 = m;
                    if (need)
                    {
                        if (! active) { active = true; seg.fresh = true; e = kMaxE; en = 0.0f; m = 1.0f; seg.m0 = 1.0f; curF = tf; curQ = tq; }
                        if (m < 1.0f)    m = juce::jmin (1.0f, m + dM);    // was finishing a fade-out
                        else if (e > 0.0f) e = juce::jmax (0.0f, e - dE);
                        else             en = juce::jmin (1.0f, en + dEn);
                    }
                    else if (active)
                    {
                        en = juce::jmax (0.0f, en - dEn);
                        if (std::abs ((curG + gDyn) * en) < 0.01)
                        {
                            en = 0.0f;
                            if (e < kMaxE) e = juce::jmin (kMaxE, e + dE);
                            // last step: crossfade out. Even at 10^4 x Q an all-pass still flips
                            // the phase of a tone sitting exactly on its centre, so no hard switch.
                            else m = juce::jmax (0.0f, m - dM);
                        }
                    }
                    seg.m1 = m;
                    gEff = (curG + gDyn) * en;
                    seg.active = active;
                    if (active && ! need && m <= 0.0f) active = false;   // from the next segment on
                }

                if (seg.active)
                {
                    if (dirty || seg.fresh || ne (pf, curF) || ne (pq, curQ) || ne (pg, curG) || ne ((double) pe, (double) e) || ne ((double) pen, (double) en) || ne (pd, gDyn) || ne ((double) pmt, (double) mt))
                    {
                        const double qEff = curQ * std::pow (10.0, (double) e);
                        const float mk = isCut (kind) ? 0.0f : mt;
                        // (both designs are stable, and so is any blend of their coefficients)
                        coeffs = mk >= 1.0f ? designMatched (kind, curF, 0.5 * gEff, qEff, sr) : designHalf (kind, curF, gEff, qEff, sr);
                        coeffsMin = mk >= 1.0f ? designMatched (kind, curF, gEff, qEff, sr) : designFull (kind, curF, gEff, qEff, sr);
                        if (mk > 0.0f && mk < 1.0f)
                        {
                            coeffs = blend (coeffs, designMatched (kind, curF, 0.5 * gEff, qEff, sr), mk);
                            coeffsMin = blend (coeffsMin, designMatched (kind, curF, gEff, qEff, sr), mk);
                        }
                        dirty = false;
                    }
                    seg.c = coeffs;
                    seg.cMin = coeffsMin;
                }
                else dirty = true;
            }
        }

        // True if any segment of this block does something (else both paths skip it).
        bool busy() const
        {
            for (int s = 0; s < numSegs; ++s) if (segs[(size_t) s].active) return true;
            return false;
        }

        // Full-response helper for the UI: magnitude in dB of the settled filter.
        static double responseDb (Kind k, double fc, double gainDb, double q, double freq, double sr, bool matched = false)
        {
            if (matched && ! isCut (k)) return magDb (designMatched (k, fc, 0.5 * gainDb, q, sr), freq, sr);
            if (k == Kind::highPass6) return 0.5 * magDb (designFull (k, fc, gainDb, q, sr), freq, sr);   // magDb is 2x
            return magDb (designHalf (k, fc, gainDb, q, sr), freq, sr);
        }

        // the same, for drawing many points of one filter: design once, then magDb() per point
        static Coeffs prototypeFor (Kind k, double fc, double gainDb, double q, double sr, bool matched)
        {
            return matched && ! isCut (k) ? designMatched (k, fc, 0.5 * gainDb, q, sr) : designHalf (k, fc, gainDb, q, sr);
        }

        int segments() const { return numSegs; }
        const Seg& seg (int s) const { return segs[(size_t) s]; }

    private:
        static constexpr float kMaxE = 4.0f;
        static constexpr double kHpOffHz = 10.0;
        // where a cut is (nearly) transparent, so where it fades in and out: a high-pass at the very
        // bottom, a low-pass at the very top, the others where they are
        double offHz (double at) const
        {
            return isHighPass (kind) ? kHpOffHz : kind == Kind::highCut24 || kind == Kind::highCut12 ? 0.45 * sr : at;
        }
        static Coeffs blend (const Coeffs& a, const Coeffs& b, double t)
        {
            return { a.b0 + t * (b.b0 - a.b0), a.b1 + t * (b.b1 - a.b1), a.b2 + t * (b.b2 - a.b2), a.a1 + t * (b.a1 - a.a1), a.a2 + t * (b.a2 - a.a2) };
        }
        static bool ne (double a, double b) { return a < b || a > b; }   // Q x 10^4 at the ends of the sweep

        double sr = 48000.0;
        Kind kind = Kind::peak;
        std::vector<Seg> segs;
        int numSegs = 0;
        double aGlide = 0.98;
        float dE = 0.1f, dEn = 0.03f, dM = 0.03f;
        double curF = 1000.0, curQ = 0.7, curG = 0.0, gEff = 0.0, gDyn = 0.0;
        float mt = 0.0f;      // 0 = RBJ designs, 1 = analog-matched
        float e = 0.0f, en = 0.0f, m = 0.0f, kc = 1.0f, dK = 0.02f;   // kc: phase-locked amount
        bool active = false, snap = true, dirty = true, matched = false;
        Coeffs coeffs, coeffsMin;
    };

    //==========================================================================
    // Runs a Stage's filter on its own path: the prototype then its reversed-numerator twin.
    class Main
    {
    public:
        void reset() { for (auto& c : st) for (auto& f : c) f.reset(); }

        void process (const Stage& stage, juce::dsp::AudioBlock<float>& block)
        {
            const int n = (int) block.getNumSamples();
            const int nch = juce::jmin ((int) block.getNumChannels(), kMaxCh);
            for (int c = 0; c < nch; ++c)
            {
                auto* x = block.getChannelPointer ((size_t) c);
                auto& f = st[(size_t) c];   // [0],[1]: phase-locked pair   [2]: ordinary filter
                for (int s = 0; s < stage.segments(); ++s)
                {
                    const auto& g = stage.seg (s);
                    const int i0 = s * Stage::kSeg, i1 = juce::jmin (n, i0 + Stage::kSeg);
                    if (! g.active || g.fresh) for (auto& b : f) b.reset();
                    if (! g.active) continue;
                    const bool useCoh = g.k0 > 0.0f || g.k1 > 0.0f;
                    const bool useMin = g.k0 < 1.0f || g.k1 < 1.0f;
                    if (useCoh)
                    {
                        load (f[0], g.c.b0, g.c.b1, g.c.b2, g.c.a1, g.c.a2);
                        load (f[1], g.c.b2, g.c.b1, g.c.b0, g.c.a1, g.c.a2);
                    }
                    else { f[0].reset(); f[1].reset(); }
                    if (useMin) load (f[2], g.cMin.b0, g.cMin.b1, g.cMin.b2, g.cMin.a1, g.cMin.a2);
                    else f[2].reset();

                    if (! useMin && g.m0 >= 1.0f && g.m1 >= 1.0f)
                    {
                        for (int i = i0; i < i1; ++i) x[i] = (float) f[1].process (f[0].process ((double) x[i]));
                        continue;
                    }
                    if (! useCoh && g.m0 >= 1.0f && g.m1 >= 1.0f)
                    {
                        for (int i = i0; i < i1; ++i) x[i] = (float) f[2].process ((double) x[i]);
                        continue;
                    }
                    float mm = g.m0, kk = g.k0;
                    const float mStep = (g.m1 - g.m0) / (float) Stage::kSeg, kStep = (g.k1 - g.k0) / (float) Stage::kSeg;
                    for (int i = i0; i < i1; ++i, mm += mStep, kk += kStep)
                    {
                        const double v = x[i];
                        const double yc = useCoh ? f[1].process (f[0].process (v)) : 0.0;
                        const double ym = useMin ? f[2].process (v) : 0.0;
                        const double y = useCoh && useMin ? ym + kk * (yc - ym) : (useCoh ? yc : ym);
                        x[i] = (float) (v + mm * (y - v));
                    }
                }
            }
        }

    private:
        static constexpr int kMaxCh = 2;
        std::array<std::array<Biquad, 3>, kMaxCh> st;
    };

    // Runs a Stage's matching all-pass on the OTHER path (only while the stage is phase-locked;
    // an ordinary filter has no all-pass twin, so then this is a straight wire).
    class Allpass
    {
    public:
        void reset() { for (auto& f : st) f.reset(); }

        void process (const Stage& stage, juce::dsp::AudioBlock<float>& block)
        {
            const int n = (int) block.getNumSamples();
            const int nch = juce::jmin ((int) block.getNumChannels(), kMaxCh);
            for (int c = 0; c < nch; ++c)
            {
                auto* x = block.getChannelPointer ((size_t) c);
                auto& f = st[(size_t) c];
                for (int s = 0; s < stage.segments(); ++s)
                {
                    const auto& g = stage.seg (s);
                    const int i0 = s * Stage::kSeg, i1 = juce::jmin (n, i0 + Stage::kSeg);
                    if (! g.active || g.fresh || (g.k0 <= 0.0f && g.k1 <= 0.0f)) f.reset();
                    if (! g.active || (g.k0 <= 0.0f && g.k1 <= 0.0f)) continue;
                    load (f, g.c.a2, g.c.a1, 1.0, g.c.a1, g.c.a2);
                    if (g.m0 >= 1.0f && g.m1 >= 1.0f && g.k0 >= 1.0f && g.k1 >= 1.0f)
                    {
                        for (int i = i0; i < i1; ++i) x[i] = (float) f.process ((double) x[i]);
                    }
                    else
                    {
                        float mm = g.m0, kk = g.k0;
                        const float mStep = (g.m1 - g.m0) / (float) Stage::kSeg, kStep = (g.k1 - g.k0) / (float) Stage::kSeg;
                        for (int i = i0; i < i1; ++i, mm += mStep, kk += kStep)
                        {
                            const double v = x[i];
                            x[i] = (float) (v + mm * kk * (f.process (v) - v));
                        }
                    }
                }
            }
        }

    private:
        static constexpr int kMaxCh = 2;
        std::array<Biquad, kMaxCh> st;
    };
}
