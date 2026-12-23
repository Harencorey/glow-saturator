#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Biquad.h"

// The dynamic and spectral bands move in steps of 32 samples (0.67 ms at 48 kHz), so this is the fastest
// attack they can honestly do. The parameter goes lower (its range is fixed); it reads and runs as this.
namespace DynTiming { inline constexpr float kMinAttackMs = 0.7f; }

// Per-band spectral suppressor: hunts for resonances inside a band's own region and cuts just
// those, instead of moving the whole band.
//
// Zero latency. A bank of narrow detectors (12 per octave) reads the key signal. Each one is
// compared with the average of its surroundings, an octave either side, in dB: a tilt or a level
// change moves both, so what's left is how far that spot STICKS OUT. Anything over the band's
// sensitivity is pulled down by a narrow bell sitting on the same frequency, up to the band's Range.
//
// The bells are ordinary minimum-phase cuts, not the phase-locked ones the static bands use: the
// phase lock needs an all-pass per filter on both paths even at rest, and a bank of narrow
// all-passes would smear transients all the time. A cut's phase is zero at its centre and bends
// only on its skirts; measure/test_spectral.py measures what that costs the Dry/Wet sum.
class SpectralSuppressor
{
public:
    static constexpr int kNodes = 120, kPerOct = 12, kBands = 8, kSeg = 32, kSpan = 9;

    struct Band
    {
        bool on = false, ext = false;
        int shape = 0;            // 0 bell, 1 low shelf, 2 high shelf: the region it may work in
        float freq = 1000.0f, q = 1.0f;
        float depth = -6.0f;      // dB: how far. Negative cuts what sticks out, positive lifts it
        float sens = 50.0f;       // 0..100: how little something has to stick out
        float attackMs = 5.0f, releaseMs = 120.0f;
    };

    static double nodeHz (int k) { return 20.0 * std::pow (2.0, (double) k / kPerOct); }

    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        usable = 0;
        while (usable < kNodes && nodeHz (usable) < 0.42 * sr) ++usable;
        for (int k = 0; k < kNodes; ++k)
        {
            const double f = juce::jmin (nodeHz (k), 0.42 * sr), w = 2.0 * juce::MathConstants<double>::pi * f / sr;
            Biquad b; b.setBandPass (f, kDetQ, sr);
            db0[k] = (float) b.b0; da1[k] = (float) b.a1; da2[k] = (float) b.a2;
            cosw[k] = std::cos (w); alpha[k] = std::sin (w) / (2.0 * kCutQ);
            const float tau = juce::jlimit (0.005f, 0.15f, 15.0f / (float) f);   // ~15 cycles, so lows read steady
            // one coefficient for every length a piece can have: host buffers aren't always whole 32s
            for (int len = 1; len <= kSeg; ++len) smooth[len][k] = std::exp (-((float) len / (float) sr) / tau);
        }
        // how far one bell reaches into its neighbours (share of its depth, in dB)
        for (int d = 0; d < kNodes; ++d)
        {
            const double r = std::pow (2.0, (double) d / kPerOct), x = r - 1.0 / r, A = std::pow (10.0, -6.0 / 40.0), y = x * kCutQ;
            reach[d] = (float) (10.0 * std::log10 ((y * y + A * A) / (y * y + 1.0 / (A * A))) / -6.0);
        }
        seg.assign ((size_t) ((maxBlock / kSeg + 2) * kNodes), 0.0f);
        reset();
    }

    void reset()
    {
        for (auto& bank : banks) bank.reset();
        for (auto& b : cut) std::fill (std::begin (b), std::end (b), 0.0f);
        for (auto& f : filters) for (auto& b : f) { b.setIdentity(); b.reset(); }
        std::fill (std::begin (lastGain), std::end (lastGain), 0.0f);
        std::fill (std::begin (draining), std::end (draining), false);
        for (auto& m : meter) m.store (0.0f);
        for (int b = 0; b < kBands; ++b) { held[b] = false; amount[b] = 1.0f; }
        live = false; numSegs = 0;
    }

    // Once per block, before process(): reads the keys and works out the cuts, one set per 32 samples.
    void detect (const std::array<Band, kBands>& bands, const juce::dsp::AudioBlock<float>& own, const juce::dsp::AudioBlock<float>* ext)
    {
        bool any = false;
        for (auto& b : bands) any = any || b.on;
        if (! any && ! live) return;
        live = true;

        // where each band may work, and which detectors that takes (plus an octave around for the average)
        float weight[kBands][kNodes] {};
        int lo[2] { kNodes, kNodes }, hi[2] { -1, -1 };
        for (int b = 0; b < kBands; ++b)
        {
            if (! bands[(size_t) b].on) continue;
            const auto& s = bands[(size_t) b];
            const int src = s.ext ? 1 : 0;
            for (int k = 0; k < usable; ++k)
            {
                const double r = nodeHz (k) / juce::jmax (20.0f, s.freq), x = s.q * (r - 1.0 / r);
                const double w = s.shape == 1 ? 1.0 / (1.0 + r * r * r * r) : s.shape == 2 ? 1.0 - 1.0 / (1.0 + r * r * r * r) : 1.0 / (1.0 + x * x);
                if (w < 0.1) continue;
                weight[b][k] = (float) w;
                lo[src] = juce::jmin (lo[src], k); hi[src] = juce::jmax (hi[src], k);
            }
        }

        const int n = (int) own.getNumSamples();
        numSegs = 0;
        bool busy = false;
        for (int i = 0; i < n; i += kSeg, ++numSegs)
        {
            const int len = juce::jmin (kSeg, n - i);
            const float dtMs = 1000.0f * (float) len / (float) sr;
            float over[2][kNodes];
            bool have[2] { false, false };
            for (int src = 0; src < 2; ++src)
            {
                const auto* key = src == 0 ? &own : ext;
                if (hi[src] < 0 || key == nullptr) { banks[src].idle(); continue; }
                const int a = juce::jmax (0, lo[src] - kPerOct), z = juce::jmin (usable - 1, hi[src] + kPerOct);
                banks[src].run (*this, *key, i, len, a, z);
                have[src] = true;
                for (int k = lo[src]; k <= hi[src]; ++k)
                {
                    // the surroundings: everything within an octave except the spot itself (a third of an octave either side)
                    const int side = juce::jmin (kPerOct, juce::jmax (6, juce::jmin (k - a, z - k)));
                    float sum = 0.0f; int cnt = 0;
                    for (int d = 4; d <= side; ++d)
                    {
                        if (k - d >= a) { sum += banks[src].db[k - d]; ++cnt; }
                        if (k + d <= z) { sum += banks[src].db[k + d]; ++cnt; }
                    }
                    over[src][k] = banks[src].db[k] < -85.0f || cnt == 0 ? -100.0f : banks[src].db[k] - sum / (float) cnt;
                }
            }

            float want[kNodes] {};
            for (int b = 0; b < kBands; ++b)
            {
                const auto& s = bands[(size_t) b];
                const int src = s.ext ? 1 : 0;
                const bool run = s.on && have[src];
                if (! held[b]) amount[b] = 1.0f;   // starts from no cut at all, so there's nothing to fade in
                if (! run && ! held[b]) continue;
                // switched off (band, EQ, or another mode): out in 20 ms, however long the Release is
                const float fade = (float) len / (0.02f * (float) sr);
                amount[b] = juce::jlimit (0.0f, 1.0f, amount[b] + (s.on ? fade : -fade));
                if (! s.on && amount[b] <= 0.0f) { std::fill (std::begin (cut[b]), std::end (cut[b]), 0.0f); held[b] = false; continue; }
                const float in = amount[b] * amount[b] * (3.0f - 2.0f * amount[b]);   // eases out at both ends: the last step has to be tiny
                const float thr = 14.0f - 0.12f * s.sens;   // 14 dB (only what screams) .. 2 dB (nearly everything)
                const float aA = std::exp (-dtMs / juce::jmax (DynTiming::kMinAttackMs, s.attackMs)), aR = std::exp (-dtMs / juce::jmax (5.0f, s.releaseMs));
                held[b] = run;
                for (int k = 0; k < usable; ++k)
                {
                    float t = 0.0f;
                    if (run && weight[b][k] > 0.0f && over[src][k] > thr)
                        t = weight[b][k] * s.depth * (1.0f - std::exp (-(over[src][k] - thr) / juce::jmax (0.5f, 0.5f * std::abs (s.depth))));
                    auto& c = cut[b][k];
                    const float co = std::abs (t) > std::abs (c) ? aA : aR;
                    c = co * c + (1.0f - co) * t;
                    if (std::abs (c) < 0.005f && std::abs (t) <= 0.0f) c = 0.0f;
                    if (std::abs (c) > 0.0f) held[b] = true;
                    if (const float now = c * in; std::abs (now) > std::abs (want[k])) want[k] = now;   // where bands overlap the stronger one wins, they don't stack
                }
            }
            // neighbouring bells add up; scale each so the total lands on what was asked for
            auto* g = &seg[(size_t) (numSegs * kNodes)];
            for (int k = 0; k < kNodes; ++k)
            {
                g[k] = 0.0f;
                if (std::abs (want[k]) <= 0.0f) continue;
                float total = 0.0f;
                for (int d = -kSpan; d <= kSpan; ++d) if (k + d >= 0 && k + d < kNodes) total += want[k + d] * reach[std::abs (d)];
                // (a neighbour going the other way never makes a bell bigger than asked)
                g[k] = total * want[k] > want[k] * want[k] ? want[k] * want[k] / total : want[k];
                busy = true;
            }
        }
        // UI: the curve these bells add up to
        const auto* g = &seg[(size_t) (juce::jmax (0, numSegs - 1) * kNodes)];
        for (int k = 0; k < kNodes; ++k)
        {
            float total = 0.0f;
            if (busy) for (int d = -kSpan; d <= kSpan; ++d) if (k + d >= 0 && k + d < kNodes) total += g[k + d] * reach[std::abs (d)];
            meter[(size_t) k].store (total);
        }
        if (! any && ! busy) { for (int k = 0; k < kNodes; ++k) if (std::abs (lastGain[k]) > 0.0f || draining[k]) return; reset(); }   // all let go: back to costing nothing
    }

    void process (juce::dsp::AudioBlock<float>& block)
    {
        if (! live || numSegs == 0) return;
        const int n = (int) block.getNumSamples(), ch = juce::jmin (2, (int) block.getNumChannels());
        for (int k = 0; k < usable; ++k)
        {
            bool used = std::abs (lastGain[k]) > 0.0f || draining[k];
            for (int s = 0; s < numSegs && ! used; ++s) used = std::abs (seg[(size_t) (s * kNodes + k)]) > 0.0f;
            if (! used) continue;
            for (int s = 0; s < numSegs; ++s)
            {
                const float g = seg[(size_t) (s * kNodes + k)];
                if (std::abs (g - lastGain[k]) > 0.0f)
                {
                    lastGain[k] = g;
                    const double A = std::pow (10.0, (double) g / 40.0), a0 = 1.0 / (1.0 + alpha[k] / A);
                    for (auto& f : filters[k])
                    {
                        f.b0 = (1.0 + alpha[k] * A) * a0; f.b2 = (1.0 - alpha[k] * A) * a0;
                        f.b1 = f.a1 = -2.0 * cosw[k] * a0; f.a2 = (1.0 - alpha[k] / A) * a0;
                    }
                }
                const int i0 = s * kSeg, i1 = juce::jmin (n, i0 + kSeg);
                for (int c = 0; c < ch; ++c)
                {
                    auto* x = block.getChannelPointer ((size_t) c);
                    auto& f = filters[k][(size_t) c];
                    for (int i = i0; i < i1; ++i) x[i] = (float) f.process ((double) x[i]);
                }
            }
            // at 0 dB a bell is a plain wire, but what it still holds rings out at its own Q: drop it once that's gone
            draining[k] = false;
            if (std::abs (lastGain[k]) <= 0.0f)
            {
                for (int c = 0; c < ch; ++c) { const auto& f = filters[k][(size_t) c]; draining[k] = draining[k] || std::abs (f.z1) + std::abs (f.z2) > 1.0e-7; }
                if (! draining[k]) for (auto& f : filters[k]) f.reset();
            }
        }
    }
    void resetFilters() { for (auto& f : filters) for (auto& b : f) b.reset(); std::fill (std::begin (draining), std::end (draining), false); }

    float nodeCutDb (int k) const { return meter[(size_t) k].load(); }   // UI thread

private:
    static constexpr double kDetQ = 8.0, kCutQ = 13.0;

    struct Bank   // detectors: two band-passes in series per node and channel, run side by side so they vectorise
    {
        float z[2][4][kNodes], pw[kNodes], db[kNodes];
        bool clean = false;
        void reset() { std::memset (z, 0, sizeof (z)); std::fill (std::begin (pw), std::end (pw), 0.0f); std::fill (std::begin (db), std::end (db), -120.0f); clean = true; }
        void idle() { if (! clean) reset(); }
        void run (const SpectralSuppressor& o, const juce::dsp::AudioBlock<float>& key, int start, int len, int a, int zz)
        {
            clean = false;
            float acc[kNodes] {};
            const int ch = juce::jmin (2, (int) key.getNumChannels());
            for (int c = 0; c < ch; ++c)
            {
                const auto* x = key.getChannelPointer ((size_t) c) + start;
                auto* s0 = z[c][0]; auto* s1 = z[c][1]; auto* s2 = z[c][2]; auto* s3 = z[c][3];
                for (int i = 0; i < len; ++i)
                {
                    const float in = x[i] + 1.0e-15f;
                    for (int k = a; k <= zz; ++k)
                    {
                        const float u = o.db0[k] * in + s0[k];
                        s0[k] = s1[k] - o.da1[k] * u;
                        s1[k] = -o.db0[k] * in - o.da2[k] * u;
                        const float y = o.db0[k] * u + s2[k];
                        s2[k] = s3[k] - o.da1[k] * y;
                        s3[k] = -o.db0[k] * u - o.da2[k] * y;
                        acc[k] += y * y;
                    }
                }
            }
            const float* sm = o.smooth[len];
            for (int k = a; k <= zz; ++k)
            {
                pw[k] = sm[k] * pw[k] + (1.0f - sm[k]) * acc[k] / (float) len;
                db[k] = 10.0f * std::log10 (pw[k] + 1.0e-12f);
            }
        }
    };

    double sr = 48000.0;
    int usable = kNodes, numSegs = 0;
    bool live = false, held[kBands] {}, draining[kNodes] {};
    float amount[kBands] { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };   // 1 = in, 0 = switched off
    float db0[kNodes] {}, da1[kNodes] {}, da2[kNodes] {}, smooth[kSeg + 1][kNodes] {}, reach[kNodes] {}, lastGain[kNodes] {};
    double cosw[kNodes] {}, alpha[kNodes] {};
    float cut[kBands][kNodes] {};
    Bank banks[2];   // 0 = this path, 1 = the sidechain
    std::array<std::array<Biquad, 2>, kNodes> filters;
    std::vector<float> seg;
    std::array<std::atomic<float>, kNodes> meter {};
};
