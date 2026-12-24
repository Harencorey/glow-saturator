#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Biquad.h"
#include "PhaseCoherent.h"
#include "Spectral.h"

#ifndef GLOW_STRIP_OS_MAXQ
 #define GLOW_STRIP_OS_MAXQ false   // lighter filters: lower latency for the colour stage
#endif

// Per-path processing for the Dry and Wet signals: 4-band EQ -> compressor -> fader.
// Everything here is real-time safe: no allocation after prepare(), no locks.

//==============================================================================
// What a band is. 'bell' (0) also means "whatever the old Shelf switch says" on bands 1 and 4, so
// sessions and automation from before the types existed keep working.
namespace BandType
{
    enum Type { bell = 0, lowShelf, highShelf, tilt, lowCut12, lowCut24, highCut12, highCut24, notch, bandPass, allPass, count };
    inline constexpr const char* names[count] { "Bell", "Low Shelf", "High Shelf", "Tilt", "Low Cut 12", "Low Cut 24", "High Cut 12", "High Cut 24", "Notch", "Band Pass", "All Pass" };
    inline constexpr const char* shortNames[count] { "BELL", "LO SH", "HI SH", "TILT", "LC 12", "LC 24", "HC 12", "HC 24", "NOTCH", "BPASS", "APASS" };
    inline bool hasGain (int t) { return t <= tilt; }                          // else Gain and the dynamics do nothing
    inline bool hasQ (int t) { return t != lowCut12 && t != highCut12; }
}

struct EqSettings
{
    static constexpr int kBands = 8;   // 1-4 always shown; 5-8 are added on the curve
    bool on = false;
    float freq[kBands] { 80.0f, 400.0f, 2500.0f, 10000.0f, 150.0f, 800.0f, 5000.0f, 7000.0f };
    float gain[kBands] {};
    float q[kBands] { 0.7f, 1.0f, 1.0f, 0.7f, 1.0f, 1.0f, 1.0f, 1.0f };
    bool lowShelf = true;    // band 1: shelf or bell
    bool highShelf = true;   // band 4: shelf or bell
    bool bandOn[kBands] { true, true, true, true, false, false, false, false };   // per-band bypass (double-click a point)
    // dynamic EQ: when the band's own region of the key signal goes over the threshold, up to
    // dynRange dB is added to the band's gain (negative = ducks, positive = expands). 0 = static.
    float dynRange[kBands] {};
    float dynThresh[kBands] { -30.0f, -30.0f, -30.0f, -30.0f, -30.0f, -30.0f, -30.0f, -30.0f };   // dBFS peak
    float dynAttack[kBands] { 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f };                   // ms
    float dynRelease[kBands] { 120.0f, 120.0f, 120.0f, 120.0f, 120.0f, 120.0f, 120.0f, 120.0f };   // ms
    bool dynExt[kBands] {};   // key: this path's own signal, or the external sidechain
    // spectral: instead of moving the whole band, cut only the resonances inside it (see Spectral.h).
    // dynRange is then how far it goes (negative cuts what sticks out, positive lifts it) and dynSens replaces the threshold.
    bool dynSpectral[kBands] {};
    float dynSens[kBands] { 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f };   // 0..100
    int type[kBands] {};     // BandType
    int typeOf (int b) const
    {
        if (b < 0 || b >= kBands) return BandType::bell;
        if (type[b] != BandType::bell) return type[b];
        return b == 0 && lowShelf ? BandType::lowShelf : b == 3 && highShelf ? BandType::highShelf : BandType::bell;
    }
    int voice = 0;           // EqVoice: CLASSIC (up to v0.1.x), OPEN, PUNCH, PASSIVE
};

// How the EQ's knobs turn into filters. All of it is curve shape, so the phase lock, Mix and
// Keep Lows work the same in every voice.
namespace EqVoice
{
    enum Voice { classic = 0, open, punch, passive, count };
    inline constexpr const char* names[count] { "CLASSIC", "OPEN", "PUNCH", "PASSIVE" };
    static constexpr int kCompanion = EqSettings::kBands, kStages = kCompanion + 1;   // the bands + PASSIVE's low-end companion

    struct Band { bool on = false; float freq = 1000.0f, gain = 0.0f, q = 1.0f; };

    // PUNCH: proportional Q. The skirt height of a bell goes with (A - 1/A) / Q, so scaling Q by
    // that keeps the skirts in place while the tip gets taller: broad at small moves, focused at
    // big ones. The Q knob reads true at 6 dB.
    inline float proportionalQ (float q, float gainDb)
    {
        const float A = std::pow (10.0f, std::abs (gainDb) / 40.0f), ref = 0.70459f;   // A - 1/A at 6 dB
        return q * juce::jlimit (0.3f, 3.0f, (A - 1.0f / A) / ref);
    }

    // what stage i (0..7 = the bands, 8 = the companion) runs for these settings
    inline Band resolve (const EqSettings& s, int i)
    {
        if (i < EqSettings::kBands)
        {
            Band b { s.bandOn[i], s.freq[i], s.gain[i], s.q[i] };
            const int t = s.typeOf (i);
            const bool shelf = t == BandType::lowShelf || t == BandType::highShelf;
            if (t == BandType::tilt) b.q *= 0.5f;   // a tilt is a broad thing
            if (! shelf && t != BandType::bell) return b;
            if (s.voice == punch && ! shelf) b.q = proportionalQ (b.q, b.gain);
            if (s.voice == passive)
            {
                // passive LC network: everything is broad
                b.q *= shelf ? 0.75f : 0.6f;
                if (i == 0 && t == BandType::lowShelf && b.gain > 0.0f)
                {
                    b.gain -= resolve (s, kCompanion).gain;
                    b.freq = juce::jmin (20000.0f, b.freq * 1.7f);   // so the knob frequency is well inside the boost
                }
            }
            return b;
        }
        // PASSIVE low shelf, boosting: the "boost and attenuate at once" move. A second, higher
        // shelf cuts while the main one boosts by the same extra amount: the bottom still lands
        // on the knob's gain, with a dip above it that clears out the low mids. Q sets the dip.
        Band c;
        c.on = s.voice == passive && s.bandOn[0] && s.typeOf (0) == BandType::lowShelf && s.gain[0] > 0.0f;
        if (! c.on) return c;
        c.freq = juce::jmin (20000.0f, s.freq[0] * 7.0f);
        c.gain = -juce::jmin (9.0f, 0.55f * s.gain[0] * juce::jlimit (0.0f, 2.0f, s.q[0] / 0.7f));
        c.q = 0.6f;
        return c;
    }
}

// 4-band EQ built from phase-coherent bands (see PhaseCoherent.h). The path that owns the
// EQ runs the bands; the other path runs their all-passes (allpassOnOtherPath), so the two
// stay in phase whatever this EQ does.
class FourBandEQ
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        for (int b = 0; b < EqVoice::kStages; ++b) stages[(size_t) b].prepare (sr, maxBlock, kindFor (EqSettings(), b));
        for (auto& d : dyn)
        {
            d.seg.assign ((size_t) (maxBlock / Coherent::Stage::kSeg + 2), 0.0f);
            d.f = -1.0;   // the detector filters were made for the old sample rate
        }
        spectral.prepare (sr, maxBlock);
        reset();
    }

    void reset() { for (auto& m : main) m.reset(); for (auto& a : comp) a.reset(); for (auto& a : comp2) a.reset(); for (auto& d : dyn) d.reset(); spectral.reset(); for (auto& ph : phase) ph.reset(); }
    void snap() { for (auto& st : stages) st.snapNext(); }

    // Dynamic EQ: works out every band's extra gain for this block, one value per 32 samples.
    // Call before plan(). own = this path's signal, ext = the sidechain (nullptr = not connected).
    void detect (const EqSettings& s, bool allowed, const juce::dsp::AudioBlock<float>& own, const juce::dsp::AudioBlock<float>* ext)
    {
        const int n = (int) own.getNumSamples();
        constexpr int kSeg = Coherent::Stage::kSeg;
        const float aFall = std::exp (-1.0f / (0.010f * (float) sr));   // peak hold, ~10 ms fall (same as the comp)
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            auto& d = dyn[(size_t) b];
            const float range = s.on && allowed && s.bandOn[b] && ! s.dynSpectral[b] && BandType::hasGain (s.typeOf (b)) ? s.dynRange[b] : 0.0f;
            const bool wanted = std::abs (range) >= 0.05f;
            d.live = wanted || std::abs (d.now) > 0.01f;
            if (! d.live) { if (std::abs (d.now) > 0.0f || d.env > 0.0f) d.reset(); d.meter.store (0.0f); continue; }

            const auto* key = s.dynExt[b] ? ext : &own;
            // listen to what the band works on: around a bell, below a low shelf, above a high shelf
            const double f = juce::jlimit (20.0, 0.45 * sr, (double) s.freq[b]);
            if (std::abs (f - d.f) > 0.01 || std::abs (s.q[b] - d.q) > 1.0e-3f || d.kind != kindFor (s, b))
            {
                d.f = f; d.q = s.q[b]; d.kind = kindFor (s, b);
                for (auto& bq : d.bp)
                {
                    if (d.kind == Coherent::Kind::lowShelf)       bq.setLowPass (f, 0.70710678, sr);
                    else if ((d.kind == Coherent::Kind::highShelf || d.kind == Coherent::Kind::tilt)) bq.setHighPass (f, 0.70710678, sr);
                    else                                          bq.setBandPass (f, juce::jlimit (0.3, 4.0, (double) d.q), sr);
                }
            }
            const int nch = key != nullptr ? juce::jmin (2, (int) key->getNumChannels()) : 0;
            for (int g = 0, i = 0; i < n; ++g)
            {
                const int start = i;
                for (const int end = juce::jmin (n, i + kSeg); i < end; ++i)
                {
                    float x = 0.0f;
                    for (int c = 0; c < nch; ++c) x = juce::jmax (x, (float) std::abs (d.bp[(size_t) c].process ((double) key->getSample (c, i))));
                    d.env = x > d.env ? x : d.env * aFall;
                }
                // eases in: 1 dB per dB just over the threshold, closing in on the full range
                const float over = juce::Decibels::gainToDecibels (d.env, -120.0f) - s.dynThresh[b], R = std::abs (range);
                const float want = wanted && over > 0.0f ? std::copysign (R * (1.0f - std::exp (-over / juce::jmax (0.05f, R))), range) : 0.0f;
                // Attack / Release act on the gain itself, so the times are what the knobs say
                const float ms = std::abs (want) > std::abs (d.now) ? juce::jmax (DynTiming::kMinAttackMs, s.dynAttack[b]) : juce::jmax (5.0f, s.dynRelease[b]);
                const float a = std::exp (-(float) (i - start) / (ms * 0.001f * (float) sr));
                d.now = a * d.now + (1.0f - a) * want;
                d.seg[(size_t) g] = d.now;
            }
            d.meter.store (d.now);
        }

        std::array<SpectralSuppressor::Band, EqSettings::kBands> sp;
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            const auto k = kindFor (s, b);
            sp[(size_t) b] = { s.on && allowed && s.bandOn[b] && s.dynSpectral[b] && BandType::hasGain (s.typeOf (b)) && std::abs (s.dynRange[b]) >= 0.05f, s.dynExt[b],
                               k == Coherent::Kind::lowShelf ? 1 : k == Coherent::Kind::highShelf || k == Coherent::Kind::tilt ? 2 : 0,
                               s.freq[b], s.q[b], s.dynRange[b], s.dynSens[b], s.dynAttack[b], s.dynRelease[b] };
        }
        spectral.detect (sp, own, ext);
    }
    float spectralCutDb (int node) const { return spectral.nodeCutDb (node); }   // UI

    float dynGainDb (int b) const { return dyn[(size_t) b].meter.load(); }   // UI: what the dynamics are adding right now

    // Once per block, before either path is processed. 'allowed' = this path is audible.
    // coherent: phase-lock to the other path (it's audible); otherwise ordinary EQ curves
    void plan (const EqSettings& s, bool allowed, int n, bool coherent = true)
    {
        for (int b = 0; b < EqVoice::kStages; ++b)
        {
            auto& st = stages[(size_t) b];
            const auto k = kindFor (s, b);
            const auto r = EqVoice::resolve (s, b);
            const bool allPass = s.typeOf (b) == BandType::allPass;
            if (b < EqSettings::kBands)
                phase[(size_t) b].set (s.on && allowed && r.on && allPass, r.freq, r.q);
            if (k != st.getKind())
            {
                // another type: the old filter fades out first, then the new one fades in
                if (st.idle()) st.setKind (k);
                else { st.plan (false, r.freq, r.gain, r.q, n, coherent, nullptr); continue; }
            }
            st.setMatched (s.voice != EqVoice::classic);
            const bool live = b < EqSettings::kBands && dyn[(size_t) b].live;
            st.plan (s.on && allowed && r.on && ! allPass, r.freq, r.gain, r.q, n, coherent, live ? dyn[(size_t) b].seg.data() : nullptr);
        }
    }

    // own path: the bands
    void process (juce::dsp::AudioBlock<float>& block)
    {
        for (int b = 0; b < EqVoice::kStages; ++b)
            if (stages[(size_t) b].busy()) main[(size_t) b].process (stages[(size_t) b], block);
        for (auto& ph : phase) ph.process (block, sr);
        spectral.process (block);
    }

    // the other path: this EQ's all-passes (state lives here, one set per EQ)
    void allpassOnOtherPath (juce::dsp::AudioBlock<float>& block)
    {
        for (int b = 0; b < EqVoice::kStages; ++b)
            if (stages[(size_t) b].busy()) comp[(size_t) b].process (stages[(size_t) b], block);
    }
    // a third path (Keep Lows' clean lows, added back to this EQ's path): the same all-passes,
    // with their own state
    void allpassOnKeepPath (juce::dsp::AudioBlock<float>& block)
    {
        for (int b = 0; b < EqVoice::kStages; ++b)
            if (stages[(size_t) b].busy()) comp2[(size_t) b].process (stages[(size_t) b], block);
    }
    void resetKeepAllpass() { for (auto& a : comp2) a.reset(); }
    void resetMain() { for (auto& m : main) m.reset(); spectral.resetFilters(); }
    void resetAllpass() { for (auto& a : comp) a.reset(); }

    // One band's own response at n frequencies, added to out[] (band 1 includes PASSIVE's companion).
    static void addBandResponse (const EqSettings& s, int band, const double* f, float* out, int n, double sampleRate = 48000.0)
    {
        for (int i : { band, band == 0 ? EqVoice::kCompanion : -1 })
        {
            if (i < 0) continue;
            const auto r = EqVoice::resolve (s, i);
            if (! r.on || s.typeOf (i) == BandType::allPass) continue;
            if (! Coherent::isCut (kindFor (s, i)) && std::abs (r.gain) < 0.01f) continue;
            const auto c = Coherent::Stage::prototypeFor (kindFor (s, i), r.freq, r.gain, juce::jmax (0.1f, r.q),
                                                          sampleRate, s.voice != EqVoice::classic);
            for (int k = 0; k < n; ++k) out[k] += (float) Coherent::magDb (c, f[k], sampleRate);
        }
    }

    // Magnitude response in dB at frequency f (for drawing the curve in the UI).
    static float responseDb (const EqSettings& s, double f, double sampleRate = 48000.0)
    {
        double total = 0.0;
        for (int b = 0; b < EqVoice::kStages; ++b)
        {
            const auto r = EqVoice::resolve (s, b);
            if (r.on && s.typeOf (b) != BandType::allPass && (Coherent::isCut (kindFor (s, b)) || std::abs (r.gain) >= 0.01f))
                total += Coherent::Stage::responseDb (kindFor (s, b), r.freq, r.gain,
                                                      juce::jmax (0.1f, r.q), f, sampleRate, s.voice != EqVoice::classic);
        }
        return (float) total;
    }

private:
    static Coherent::Kind kindFor (const EqSettings& s, int b)
    {
        using K = Coherent::Kind;
        if (b == EqVoice::kCompanion) return K::lowShelf;
        switch (s.typeOf (b))
        {
            case BandType::lowShelf:  return K::lowShelf;
            case BandType::highShelf: return K::highShelf;
            case BandType::tilt:      return K::tilt;
            case BandType::lowCut12:  return K::lowCut12;
            case BandType::lowCut24:  return K::lowCut24;
            case BandType::highCut12: return K::highCut12;
            case BandType::highCut24: return K::highCut24;
            case BandType::notch:     return K::notch;
            case BandType::bandPass:  return K::bandPass;
            default:                  return K::peak;   // (an all-pass runs on its own, see PhaseBand)
        }
    }

    // An all-pass band: turns the phase of this path only, which is what it's for (so it's the
    // one band type that is NOT matched on the other path). Fades in and out over 20 ms.
    struct PhaseBand
    {
        std::array<Biquad, 2> f;
        bool want = false;
        float freq = 1000.0f, q = 1.0f, curF = 1000.0f, curQ = 1.0f, mix = 0.0f;
        void set (bool on, float hz, float qq) { want = on; freq = hz; q = qq; }
        void reset() { for (auto& b : f) b.reset(); mix = want ? 1.0f : 0.0f; curF = freq; curQ = q; }
        void process (juce::dsp::AudioBlock<float>& block, double sr)
        {
            if (! want && mix <= 0.0f) return;
            if (mix <= 0.0f) { curF = freq; curQ = q; for (auto& b : f) b.reset(); }
            const int n = (int) block.getNumSamples(), nch = juce::jmin (2, (int) block.getNumChannels());
            const float step = (float) (1.0 / (0.02 * sr)) * (want ? 1.0f : -1.0f);
            for (int i0 = 0; i0 < n; i0 += 32)
            {
                const int i1 = juce::jmin (n, i0 + 32);
                const float a = std::exp (-(float) (i1 - i0) / (0.03f * (float) sr));
                curF = freq * std::pow (curF / freq, a);
                curQ = q + (curQ - q) * a;
                const double w = juce::MathConstants<double>::twoPi * juce::jlimit (5.0, 0.45 * sr, (double) curF) / sr;
                const double al = std::sin (w) / (2.0 * juce::jmax (0.1, (double) curQ)), n0 = 1.0 / (1.0 + al);
                const double c1 = -2.0 * std::cos (w) * n0, c2 = (1.0 - al) * n0, m0 = mix;
                for (int c = 0; c < nch; ++c)
                {
                    auto& b = f[(size_t) c];
                    b.b0 = c2; b.b1 = c1; b.b2 = 1.0; b.a1 = c1; b.a2 = c2;
                    auto* x = block.getChannelPointer ((size_t) c);
                    float m = (float) m0;
                    for (int i = i0; i < i1; ++i)
                    {
                        m = juce::jlimit (0.0f, 1.0f, m + step);
                        x[i] = (float) (x[i] + m * (b.process ((double) x[i]) - x[i]));
                    }
                    mix = m;
                }
            }
        }
    };
    std::array<PhaseBand, EqSettings::kBands> phase;

    struct Dyn
    {
        std::array<Biquad, 2> bp;
        std::vector<float> seg;      // extra gain per 32-sample segment, dB
        float env = 0.0f, now = 0.0f, q = -1.0f;
        double f = -1.0;
        Coherent::Kind kind = Coherent::Kind::peak;
        bool live = false;
        std::atomic<float> meter { 0.0f };
        void reset() { for (auto& b : bp) b.reset(); env = now = 0.0f; }
    };
    std::array<Dyn, EqSettings::kBands> dyn;
    SpectralSuppressor spectral;

    double sr = 48000.0;
    std::array<Coherent::Stage, EqVoice::kStages> stages;
    std::array<Coherent::Main, EqVoice::kStages> main;
    std::array<Coherent::Allpass, EqVoice::kStages> comp, comp2;
};

//==============================================================================
// Input-driven compressor: no threshold control - Input drives the signal into a
// fixed threshold, Output sets the level after. Ratio buttons with knee that gets harder
// as the ratio goes up, a "Nuke" brickwall setting, optional detector high-pass (so lows
// don't pump the comp), and two distortion colours.
struct CompSettings
{
    bool on = false;
    float inputDb = 0.0f;     // -12 .. +36 dB into the comp
    float attackMs = 5.0f;    // 0.05 .. 30 ms
    float releaseMs = 200.0f; // 50 .. 3500 ms
    int ratio = 3;            // index into kRatios: 1:1 2 3 4 6 10 20 Nuke
    float outputDb = 0.0f;    // -24 .. +24 dB
    int colour = 0;           // 0 clean, 1 Dist 2 (2nd harmonic), 2 Dist 3 (3rd harmonic)
    bool detectorHpf = false; // 100 Hz high-pass on the detector only
    float mix = 100.0f;       // 0..100 %: parallel blend of the uncompressed signal
    bool autoMakeup = false;  // automatic makeup gain from Input + Ratio (Output trims on top)
    int voice = 0;            // CompVoice: CLASSIC (up to v0.1.x) or STRESS
    bool extKey = false;       // detector listens to the external sidechain. Input then sets the key's level
                               // (the audio itself stays put) and Auto Makeup stands aside, so it ducks
    bool detectorEmph = false; // detector boosted around 6 kHz: reacts to harsh upper mids
};

// STRESS follows the published behaviour of the classic knob-per-ratio hardware (its manual and
// spec sheet; no measurements of a unit yet, so numbers marked "est." are to be tuned by ear):
//  - every ratio has its own knee: ~30 dB wide and parabolic at 2:1, tightening to nearly hard
//    at 20:1 (the 30 dB is published, the ones between are est.)
//  - 10:1 is an optical type: part of the release hangs on, longer the longer it has been
//    compressing, stretching to ~20 s at the slowest Release
//  - NUKE releases on a log curve: quick at first, then slower as it comes back up
//  - the detector high-pass is a gentle 100 Hz, 6 dB/oct; optional 6 kHz detector emphasis
//  - DIST 2 is mostly 2nd harmonic; DIST 3 adds 3rd on top of the 2nd rather than replacing it.
//    Around 1 % at the threshold level, rising to several % when pushed
namespace CompVoice
{
    enum Voice { classic = 0, stress, count };
    inline constexpr const char* names[count] { "CLASSIC", "STRESS" };
}

class Compressor
{
public:
    static constexpr int kNumRatios = 8;
    static inline const char* ratioNames[kNumRatios] { "1:1", "2:1", "3:1", "4:1", "6:1", "10:1", "20:1", "NUKE" };
    static inline const char* colourNames[3] { "CLEAN", "DIST 2", "DIST 3" };

    // osFactor: the strip's oversampling factor (gain, colour and Mix all run oversampled)
    void prepare (double sampleRate, int numChannels, int osFactor, int maxBlock)
    {
        sr = sampleRate;
        nch = juce::jlimit (1, kMaxCh, numChannels);
        factor = juce::jmax (1, osFactor);
        for (auto& f : scHpf) f.setHighPass (100.0, 0.70710678, sr);
        for (auto& f : scHpf6) f.setOnePoleHighPass (100.0, sr);
        for (auto& f : scEmph) f.setPeak (juce::jmin (6000.0, 0.45 * sr), 9.0, 0.7, sr);   // amount and width: est.
        for (auto& f : dcBlock) f.setOnePoleHighPass (5.0, sr * factor);
        gComp.assign ((size_t) maxBlock + 1, 1.0f);
        gOut.assign ((size_t) maxBlock + 1, 1.0f);
        gMix.assign ((size_t) maxBlock + 1, 0.0f);
        smIn.reset (sr, 0.03); smInA.reset (sr, 0.03); smOut.reset (sr, 0.03);
        smMix.reset (sr, 0.02);
        smMix.setCurrentAndTargetValue (0.0f);
        reset();
        active = false;
    }

    void reset()
    {
        for (auto& f : scHpf) f.reset();
        for (auto& f : scHpf6) f.reset();
        for (auto& f : scEmph) f.reset();
        optoFast = optoMem = 0.0f;
        for (auto& f : dcBlock) f.reset();
        grDb = 0.0f;
        env = 0.0f;
        powIn = powOut = 0.0;
        lastComp = lastOut = 1.0f;
        lastMix = smMix.getCurrentValue();
    }

    // Base rate: detector + gain computer. Fills this block's gain curves and returns true if
    // the comp does anything this block (it fades in/out over 20 ms when switched).
    // key: the external sidechain, or nullptr when it isn't connected
    bool analyse (const juce::dsp::AudioBlock<float>& block, const CompSettings& s, const juce::dsp::AudioBlock<float>* key)
    {
        smMix.setTargetValue (s.on ? juce::jlimit (0.0f, 1.0f, s.mix * 0.01f) : 0.0f);
        if (! s.on && ! smMix.isSmoothing())
        {
            smMix.setCurrentAndTargetValue (0.0f);
            meterGr.store (0.0f);
            active = false;
            return false;
        }
        if (! active)
        {
            // switching on: clean detector, gains straight to their settings, Mix fades in
            active = true;
            smIn.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (s.inputDb));
            smInA.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (s.extKey ? 0.0f : s.inputDb));
            reset();
            makeupNow = -s.inputDb;   // first guess until it has measured the material
            smOut.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputGainDb (s)));
        }

        const int n = (int) block.getNumSamples();
        const int ch = juce::jmin ((int) block.getNumChannels(), nch);
        smIn.setTargetValue (juce::Decibels::decibelsToGain (s.inputDb));
        smInA.setTargetValue (juce::Decibels::decibelsToGain (s.extKey ? 0.0f : s.inputDb));
        const auto* det1 = s.extKey ? key : &block;
        const int detCh = det1 != nullptr ? juce::jmin ((int) det1->getNumChannels(), kMaxCh) : 0;
        smOut.setTargetValue (juce::Decibels::decibelsToGain (outputGainDb (s)));

        const int r = juce::jlimit (0, kNumRatios - 1, s.ratio);
        const float ratio = kRatio[r];
        const bool stress = s.voice == CompVoice::stress;
        const bool opto = stress && r == kOptoRatio;
        const float knee = stress ? kKneeStress[r] : kKnee[r];
        const float slope = 1.0f - 1.0f / ratio;            // 0 at 1:1, ~1 at Nuke
        const bool nuke = r == kNumRatios - 1;
        // Nuke: brickwall-fast attack regardless of the knob, like slamming the real thing
        // (STRESS: the Attack knob keeps working on NUKE, as on the hardware; the optical type can't
        // react faster than a couple of ms)
        const float atkMs = nuke && ! stress ? juce::jmin (s.attackMs, 0.1f) : opto ? juce::jmax (s.attackMs, 2.0f) : s.attackMs;
        const float aAtk = std::exp (-1.0f / (juce::jmax (0.02f, atkMs) * 0.001f * (float) sr));
        const float aRel = std::exp (-1.0f / (juce::jmax (10.0f, s.releaseMs) * 0.001f * (float) sr));
        const float aEnv = std::exp (-1.0f / (0.010f * (float) sr));

        const float kRelNuke = 1.0f / (juce::jmax (10.0f, s.releaseMs) * 0.001f * (float) sr);
        const float aMemUp = std::exp (-1.0f / (0.6f * (float) sr));   // the cell "warms up" over ~0.6 s (est.)
        const float aMemDn = std::exp (-1.0f / (kOptoTail * juce::jmax (10.0f, s.releaseMs) * 0.001f * (float) sr));

        float minGain = 0.0f;
        double sumIn = 0.0, sumOut = 0.0;   // for auto makeup: level before vs after compression
        for (int i = 0; i < n; ++i)
        {
            const float gIn = smIn.getNextValue(), gAudio = smInA.getNextValue();

            // stereo-linked detector (peak of all channels, optionally high-passed)
            float det = 0.0f;
            for (int c = 0; c < detCh; ++c)
            {
                double d = (double) det1->getSample (c, i) * gIn;
                if (s.detectorHpf) d = stress ? scHpf6[(size_t) c].process (d) : scHpf[(size_t) c].process (d);
                if (s.detectorEmph) d = scEmph[(size_t) c].process (d);
                det = juce::jmax (det, (float) std::abs (d));
            }

            // peak-hold envelope (instant rise, ~10 ms fall) so the gain follows the
            // signal's envelope rather than every individual waveform peak
            env = det > env ? det : env * aEnv;

            const float target = staticCurve (juce::Decibels::gainToDecibels (env, -120.0f), slope, knee);

            // attack when more reduction is needed, release when less
            if (opto)
            {
                // fast part follows Attack/Release; the memory charges while it's compressing and
                // holds about half of the reduction on a long tail
                optoFast = target < optoFast ? aAtk * optoFast + (1.0f - aAtk) * target
                                             : aRel * optoFast + (1.0f - aRel) * target;
                optoMem = optoFast < optoMem ? aMemUp * optoMem + (1.0f - aMemUp) * optoFast
                                             : aMemDn * optoMem + (1.0f - aMemDn) * optoFast;
                const float want = juce::jmin (optoFast, 0.5f * optoMem);
                // 1 ms glue so switching in from another ratio can't step
                grDb += juce::jmin (1.0f, 1000.0f / (float) sr) * (want - grDb);
            }
            else if (stress && nuke && target >= grDb)
            {
                // log release: starts at 2.5x the knob's speed, slows to 0.4x as the reduction runs out
                const float left = juce::jmin (1.0f, (target - grDb) / 12.0f);
                grDb += kRelNuke * (0.4f + 2.1f * left) * (target - grDb);
            }
            else
                grDb = target < grDb ? aAtk * grDb + (1.0f - aAtk) * target
                                     : aRel * grDb + (1.0f - aRel) * target;
            if (! opto) { optoFast = grDb; optoMem = 0.0f; }
            minGain = juce::jmin (minGain, grDb);
            gComp[(size_t) i] = juce::Decibels::decibelsToGain (grDb) * gAudio;
            for (int c = 0; c < ch; ++c)
            {
                const double xin = block.getSample (c, i);
                sumIn += xin * xin;
                sumOut += xin * xin * (double) gComp[(size_t) i] * gComp[(size_t) i];
            }
            gOut[(size_t) i] = smOut.getNextValue();
            gMix[(size_t) i] = smMix.getNextValue();
        }
        meterGr.store (minGain);

        // Auto makeup, measured: the level going in vs. the level after Input + compression,
        // averaged over ~1.5 s (only while there's signal), so whatever the compressor takes away
        // comes back. Slow on purpose: it matches loudness, it can't pump.
        const double pin = sumIn / juce::jmax (1, n * ch), pout = sumOut / juce::jmax (1, n * ch);
        if (pin > 1.0e-8)
        {
            if (powIn <= 0.0 || powOut <= 0.0) { powIn = pin; powOut = pout; }
            const double a = std::exp (-(double) n / (1.5 * sr));
            powIn = a * powIn + (1.0 - a) * pin;
            powOut = a * powOut + (1.0 - a) * pout;
            if (powOut > 1.0e-20)
                makeupNow = juce::jlimit (-36.0f, 30.0f, (float) (10.0 * std::log10 (powIn / powOut)));
        }
        meterMakeup.store (s.autoMakeup && ! s.extKey ? makeupNow : 0.0f);
        return true;
    }

    // Oversampled: gain -> colour -> output, blended with the untouched signal by Mix.
    // Both sides of the blend come from the same oversampled signal, so the parallel
    // blend is phase-exact (the gain curves are interpolated up to the oversampled rate).
    void process (juce::dsp::AudioBlock<float>& up, const CompSettings& s)
    {
        const int nu = (int) up.getNumSamples();
        const int n = nu / factor;
        const int ch = juce::jmin ((int) up.getNumChannels(), nch);
        const float inv = 1.0f / (float) factor;
        const int col = s.voice == CompVoice::stress && s.colour > 0 ? s.colour + 2 : s.colour;
        for (int c = 0; c < ch; ++c)
        {
            auto* x = up.getChannelPointer ((size_t) c);
            auto& dc = dcBlock[(size_t) c];
            float pc = lastComp, po = lastOut, pm = lastMix;
            for (int i = 0; i < n; ++i)
            {
                const float dcmp = (gComp[(size_t) i] - pc) * inv, dout = (gOut[(size_t) i] - po) * inv, dmix = (gMix[(size_t) i] - pm) * inv;
                for (int k = 0; k < factor; ++k)
                {
                    pc += dcmp; po += dout; pm += dmix;
                    const float u = x[i * factor + k];
                    const float y = colourise (u * pc, col, dc) * po;
                    x[i * factor + k] = u + pm * (y - u);
                }
                pc = gComp[(size_t) i]; po = gOut[(size_t) i]; pm = gMix[(size_t) i];
            }
        }
        if (n > 0) { lastComp = gComp[(size_t) n - 1]; lastOut = gOut[(size_t) n - 1]; lastMix = gMix[(size_t) n - 1]; }
    }

    float getGainReductionDb() const { return meterGr.load(); }

    // UI: the makeup gain Auto Makeup is applying right now, in dB (0 when off)
    float getMakeupDb() const { return meterMakeup.load(); }

private:
    float outputGainDb (const CompSettings& s) const
    {
        return s.outputDb + (s.autoMakeup && ! s.extKey ? makeupNow : 0.0f);
    }

    // static curve (soft knee): gain change in dB (<= 0) for a detector level in dB
    static float staticCurve (float xDb, float slope, float knee)
    {
        const float over = xDb - kThresholdDb;
        if (slope <= 0.0f) return 0.0f;
        if (2.0f * over > knee) return -slope * over;
        if (knee > 0.0f && 2.0f * over > -knee) return -slope * (over + 0.5f * knee) * (over + 0.5f * knee) / (2.0f * knee);
        return 0.0f;
    }

    static constexpr int kMaxCh = 2;
    static constexpr float kThresholdDb = -18.0f;    // fixed: Input sets how hard you hit it
    static constexpr float kRatio[kNumRatios] { 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 10.0f, 20.0f, 1000.0f };
    static constexpr float kKnee[kNumRatios]  { 0.0f, 12.0f, 10.0f, 8.0f, 6.0f, 4.0f, 2.0f, 0.0f };   // dB
    static constexpr float kKneeStress[kNumRatios] { 0.0f, 30.0f, 24.0f, 16.0f, 12.0f, 12.0f, 2.0f, 1.0f };
    static constexpr int kOptoRatio = 5;        // 10:1
    static constexpr float kOptoTail = 5.7f;    // 3.5 s Release -> 20 s tail

    // Distortion colours. Bounded curves, so they behave at any level:
    //  Dist 2: even-order bend (2nd harmonic). Only the bend is DC-blocked, so the
    //          fundamental passes with zero phase shift (keeps the parallel blend exact).
    //  Dist 3: symmetric soft saturation (3rd harmonic), like a tape/transformer edge
    static inline float colourise (float x, int mode, Biquad& dc) noexcept
    {
        if (mode == 1)
        {
            const float xx = x * x;
            return x + (float) dc.process ((double) (0.35f * xx / (1.0f + xx)));
        }
        if (mode == 2)
            return x / std::sqrt (1.0f + 1.6f * x * x);   // unity small-signal gain
        if (mode >= 3)   // STRESS: 3 = DIST 2, 4 = DIST 3
        {
            const float xx = x * x, k2 = mode == 3 ? 0.16f : 0.09f, k3 = mode == 3 ? 0.3f : 2.6f;
            return x / std::sqrt (1.0f + k3 * xx) + (float) dc.process ((double) (k2 * xx / (1.0f + xx)));
        }
        return x;
    }

    double sr = 48000.0;
    int nch = 2, factor = 4;
    std::array<Biquad, kMaxCh> scHpf, scHpf6, scEmph, dcBlock;
    std::vector<float> gComp, gOut, gMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smIn { 1.0f }, smInA { 1.0f }, smOut { 1.0f };
    juce::SmoothedValue<float> smMix;
    float optoFast = 0.0f, optoMem = 0.0f;   // STRESS 10:1: the cell's fast part and its memory
    float grDb = 0.0f, env = 0.0f, lastComp = 1.0f, lastOut = 1.0f, lastMix = 0.0f;
    double powIn = 0.0, powOut = 0.0;
    float makeupNow = 0.0f;
    std::atomic<float> meterMakeup { 0.0f };
    bool active = false;
    std::atomic<float> meterGr { 0.0f };
};

//==============================================================================
// Mono feed for the analyser: audio thread writes, UI thread reads. Off (free) unless a panel is open.
class SpectrumTap
{
public:
    void setOn (bool b) { on.store (b); }
    void push (const juce::dsp::AudioBlock<float>& b) noexcept
    {
        if (! on.load()) return;
        const int nch = juce::jmin (2, (int) b.getNumChannels());
        const auto w = fifo.write (juce::jmin ((int) b.getNumSamples(), fifo.getFreeSpace()));
        int i = 0;
        w.forEach ([&] (int k)
        {
            float v = 0.0f;
            for (int c = 0; c < nch; ++c) v += b.getSample (c, i);
            buf[(size_t) k] = v / (float) juce::jmax (1, nch); ++i;
        });
    }
    template <typename Fn> void pull (Fn&& fn) { const auto r = fifo.read (fifo.getNumReady()); r.forEach ([&] (int k) { fn (buf[(size_t) k]); }); }
private:
    static constexpr int N = 32768;
    juce::AbstractFifo fifo { N };
    std::array<float, N> buf {};
    std::atomic<bool> on { false };
};

//==============================================================================
// One path (Dry or Wet): EQ (+ the other path's EQ all-passes) -> Comp (with Mix) -> fader,
// plus a post-fader peak meter.
class ChannelStrip
{
public:
    struct Settings
    {
        float levelDb = 0.0f;   // fader; at or below kOffDb the path is switched off
        EqSettings eq;
        CompSettings comp;
        bool mute = false, solo = false;
        bool compFirst = false; // order: false = EQ -> Comp, true = Comp -> EQ
        bool audible = true;    // mute/solo resolved across both paths (set by GlowDSP)
    };
    static constexpr float kOffDb = -60.0f;

    void prepare (double sampleRate, int numChannels, int maxBlock)
    {
        // The comp runs 4x oversampled (2x at 88.2k and up). The oversampler runs on every block
        // (even with the comp off) so the strip's latency never changes and Dry/Wet stay aligned.
        const size_t stages = sampleRate < 60000.0 ? 2 : 1;   // ~192 kHz for the comp
        os = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) juce::jmax (1, numChannels), stages,
                 juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, GLOW_STRIP_OS_MAXQ, true);
        os->initProcessing ((size_t) maxBlock);
        eq.prepare (sampleRate, maxBlock);
        comp.prepare (sampleRate, numChannels, (int) os->getOversamplingFactor(), maxBlock);
        smLevel.reset (sampleRate, 0.05);
        smAudible.reset (sampleRate, 0.01);   // mute/solo: 10 ms, click-free
        swapStep = (float) (1.0 / (0.015 * sampleRate));   // order switch: 15 ms down, 15 ms up
        swapGain = 1.0f;
        first = true;
        stale = true;
    }

    void reset() { eq.reset(); comp.reset(); if (os) os->reset(); eq.snap(); }

    int getLatencySamples() const { return os ? (int) std::round (os->getLatencyInSamples()) : 0; }

    // Is this path audible (fader up, or still fading)? Its EQ only engages while it is.
    bool isActive (const Settings& s) const { return s.levelDb > kOffDb || ! isMutedSteady(); }

    // Step 1, once per block for BOTH strips before either is processed: the EQ plans
    // (block = what this path is about to process, for the dynamic bands; sc = the sidechain).
    void planEq (const Settings& s, bool allowed, const juce::dsp::AudioBlock<float>& block, const juce::dsp::AudioBlock<float>* sc, bool coherent)
    {
        eq.detect (s.eq, allowed, block, sc);
        eq.plan (s.eq, allowed, (int) block.getNumSamples(), coherent);
    }
    SpectrumTap tapPre, tapPost;
    // Delta's reference: this path's EQ as an all-pass, with its own state (see GlowDSP::applyDelta)
    void allpassOnReference (juce::dsp::AudioBlock<float>& block) { eq.allpassOnKeepPath (block); }
    void resetReference() { eq.resetKeepAllpass(); }
    float dynGainDb (int b) const { return eq.dynGainDb (b); }
    float spectralCutDb (int node) const { return eq.spectralCutDb (node); }

    // Step 2: the audio. 'other' is the opposite path's strip (for its EQ all-passes).
    void process (juce::dsp::AudioBlock<float>& block, const Settings& s, ChannelStrip& other, const juce::dsp::AudioBlock<float>* sc)
    {
        const float target = s.levelDb <= kOffDb ? 0.0f : juce::Decibels::decibelsToGain (s.levelDb);
        smLevel.setTargetValue (target);
        if (first) { smLevel.setCurrentAndTargetValue (target); first = false; }

        // skip the processing entirely while the path is fully muted
        if (! smLevel.isSmoothing() && target <= 0.0f)   // fully muted
        {
            block.clear();
            stale = true;
            return;
        }
        if (stale)   // coming back on: start from a clean state
        {
            eq.resetMain(); other.eq.resetAllpass(); comp.reset(); if (os) os->reset();
            compFirst = s.compFirst; swapGain = 1.0f;
            stale = false;
        }

        // order switch: fade the path out (15 ms, raised cosine), swap at silence, fade back in
        if (s.compFirst != compFirst && swapGain <= 0.0f) compFirst = s.compFirst;
        const bool swapping = s.compFirst != compFirst || swapGain < 1.0f;

        tapPre.push (block);
        other.eq.allpassOnOtherPath (block);   // phase-match the other path's EQ
        if (! compFirst) eq.process (block);
        const bool compOn = comp.analyse (block, s.comp, sc);
        auto up = os->processSamplesUp (block);
        if (compOn) comp.process (up, s.comp);
        os->processSamplesDown (block);
        if (compFirst) eq.process (block);
        tapPost.push (block);

        const int n = (int) block.getNumSamples();
        smAudible.setTargetValue (s.audible ? 1.0f : 0.0f);
        if (firstAudible) { smAudible.setCurrentAndTargetValue (smAudible.getTargetValue()); firstAudible = false; }
        const float swapDir = s.compFirst != compFirst ? -swapStep : swapStep;
        float peak = 0.0f;
        for (size_t c = 0; c < block.getNumChannels(); ++c)
        {
            auto* x = block.getChannelPointer (c);
            auto g = smLevel;
            auto a = smAudible;
            float sw = swapGain;
            if (swapping)
                for (int i = 0; i < n; ++i)
                {
                    sw = juce::jlimit (0.0f, 1.0f, sw + swapDir);
                    const float shaped = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * sw);
                    x[i] *= g.getNextValue() * a.getNextValue() * shaped;
                    peak = juce::jmax (peak, std::abs (x[i]));
                }
            else
                for (int i = 0; i < n; ++i)
                {
                    x[i] *= g.getNextValue() * a.getNextValue();
                    peak = juce::jmax (peak, std::abs (x[i]));
                }
        }
        smLevel.skip (n);
        smAudible.skip (n);
        if (swapping) swapGain = juce::jlimit (0.0f, 1.0f, swapGain + swapDir * (float) n);
        // hold the highest peak until the UI reads it, so no block's peak is missed
        float prev = meterPeak.load();
        while (peak > prev && ! meterPeak.compare_exchange_weak (prev, peak)) {}
    }

    // true when the fader is at Off and not moving (the path outputs silence)
    bool isMutedSteady() const { return ! first && ! smLevel.isSmoothing() && smLevel.getTargetValue() <= 0.0f; }

    // UI thread: returns the peak since the last call and clears it
    float takePeak() { return meterPeak.exchange (0.0f); }
    float getGainReductionDb() const { return comp.getGainReductionDb(); }
    float getMakeupDb() const { return comp.getMakeupDb(); }

private:
    FourBandEQ eq;
    Compressor comp;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    bool stale = true;
    juce::SmoothedValue<float> smLevel, smAudible;
    bool first = true, firstAudible = true, compFirst = false;
    float swapGain = 1.0f, swapStep = 0.003f;
    std::atomic<float> meterPeak { 0.0f };
};
