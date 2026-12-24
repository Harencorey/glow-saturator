#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Biquad.h"
#include "DriveMap.h"
#include "ChannelStrip.h"
#include "DryPhase.h"
#include "DriveTypes.h"
#include "TypeMap.h"

// The whole signal path, independent of the plugin wrapper so the offline
// render tool (tools/RenderTool.cpp) runs the exact same code the plugin does.
//
//  in ─┬─ HPF → pre-sat EQ (mid bell, high shelf, up to 6 more bells) → input coupling (HPFs) → low bump → presence dip
//      │   → [oversampled to ~384 kHz: input tube stage → coupling cap → Drive(+Odd) gain → output stage]
//      │   → DC blocker → (Link: mirror of the pre-sat EQ) → (+ Keep lows) → WET strip (EQ → Comp/Mix → fader) ─┐
//      └─ dry → same oversampling filters (no saturation) → phase-match all-passes → DRY strip ──────────────────┴─ sum → Output
//
// Keep lows: the lows the HPF takes away skip the tubes and come back clean. They're taken from
// the dry path's latency-matched clean copy, given the tube path's fixed (linear) voicing - its
// coupling high-passes and low bump - and then (HPF all-pass) - (HPF): exactly what the
// phase-locked HPF removed. So with clean tubes, HPF + Keep lows sounds the same as no HPF.
//
// Dry/Wet phase: the dry path goes through an identical copy of the oversampling filters, so
// its latency and top-end phase match the wet path exactly, plus an all-pass (flat magnitude)
// fitted to the wet path's fixed low-end filters. Every user filter (HPF, shelves, both strip
// EQs) is phase-coherent (PhaseCoherent.h): its phase is exactly an all-pass, and the other
// path runs that all-pass. So Dry + Wet sum in phase whatever either side is doing.
//
// Even/Odd: each tube stage's curve f(x) is split into its odd part (f(x)-f(-x))/2 and
// its even part (f(x)+f(-x))/2. Only the even part makes even harmonics, so scaling it
// (Even knob) changes 2nd/4th/6th... without touching the odd ones. Odd sets how hard the
// output stage clips (symmetric clipping = odd harmonics). At 50/50 both are as measured.
// The tube stages' knee function h(b) = (1 + b^s)^(-1/s) on b in [0, 1], tabulated with
// Catmull-Rom interpolation. Replaces two pow() calls per sample; matches the exact
// formula to better than -120 dB. Rebuilt only when the knee hardness s changes.
class KneeTable
{
public:
    void build (float s) noexcept
    {
        sharp = s;
        for (int k = 0; k < N + 4; ++k)
        {
            const double b = std::abs ((double) (k - 1) / N);
            t[(size_t) k] = (float) std::pow (1.0 + std::pow (b, (double) s), -1.0 / (double) s);
        }
    }
    // a change of 0.1 % in knee hardness is far below audibility; avoids rebuilding every block
    bool needs (float s) const noexcept { return std::abs (s - sharp) > 1.0e-3f * s; }

    inline float operator() (float b) const noexcept   // b in [0, 1]
    {
        const float pos = b * (float) N;
        const int i = juce::jlimit (0, N - 1, (int) pos);
        const float f = pos - (float) i;
        const float y0 = t[(size_t) i], y1 = t[(size_t) i + 1], y2 = t[(size_t) i + 2], y3 = t[(size_t) i + 3];
        return y1 + 0.5f * f * (y2 - y0 + f * (2.0f * y0 - 5.0f * y1 + 4.0f * y2 - y3 + f * (3.0f * (y1 - y2) + y3 - y0)));
    }

private:
    static constexpr int N = 2048;
    std::array<float, N + 4> t {};
    float sharp = -1.0f;
};

class GlowDSP
{
public:
    // HPF knob: the bottom of its travel is Off, then it starts at 20 Hz
    static constexpr float kHpfOffHz = 19.0f, kHpfMinHz = 20.0f;
    struct Params
    {
        int type = DriveTypes::tube;   // TUBE / IRON / TAPE / DIODE
        bool magMemory = false; // IRON / TAPE: magnetic memory (hysteresis)
        float drive = 25.0f;    // 0..100     macro: more of both even and odd
        float even = 50.0f;     // 0..100     50 = as measured, 0 = no even harmonics, 100 = 3x
        float odd = 50.0f;      // 0..100     50 = as measured, -/+12 dB of clipping depth at 0/100
        float density = 50.0f;  // 0..100     input-stage heat: 50 = measured, 0 = clean, 100 = +12 dB hotter
        float hpfHz = kHpfOffHz; // Off, or 20..1000 Hz   pre-saturation high-pass
        int hpfSlope = 2;       // HPF slope: 0 = 6, 1 = 12, 2 = 24, 3 = 36 dB/oct
        bool keepLows = false;  // what the HPF removes skips the tubes and is added back clean
        bool ironLowsMatch = true;   // IRON + Keep Lows: the lows come back at the right level whatever Odd is (false = as up to v0.1.33)
        float outputDb = 0.0f;  // -24..+12 dB
        bool autoGain = false;  // match output loudness to input (before the Output trim)
        float envAmount = 0.0f; // -100..+100 %: envelope follower moves Drive with the input's dynamics
        float envSpeed = 50.0f; // 0..100: slow (follows phrases) .. fast (follows hits)
        EqSettings preEq = [] { EqSettings e; e.lowShelf = false; e.bandOn[0] = false; e.bandOn[2] = false; return e; }();
                                // pre-saturation EQ: band 2 = mid bell, band 4 = high shelf; the others are bells added on the curve
        bool preEqLink = false; // mirror it after the tubes at opposite gain
        float inputDb = 0.0f;   // -24..+24 dB input trim, before everything (auto gain measures before it)
        float mix = 100.0f;     // 0..100 %: linear crossfade dry (0) .. wet (100)
        ChannelStrip::Settings dry { 0.0f, {}, {} }, wet { 0.0f, {}, {} };   // each path's EQ + comp (before the Mix)
    };

    // Older settings had Dry/Wet levels (independent faders, summed). The same blend as a Mix
    // position plus an overall gain: Mix = w / (w + d), gain = w + d (linear). d, w are linear gains.
    static void legacyMix (float d, float w, float& mix, float& gainDb)
    {
        gainDb = 0.0f;
        if (d <= 0.0f && w <= 0.0f) { mix = 100.0f; return; }
        mix = 100.0f * w / (w + d);
        gainDb = juce::Decibels::gainToDecibels (w + d);
    }

    void prepare (double sampleRate, int maxBlock, int numChannels)
    {
        sr = sampleRate;
        channels = juce::jmax (1, numChannels);

        // keep the tube stages at ~384 kHz whatever the session rate: 8x at 44.1/48k,
        // 4x at 88.2/96k, 2x at 176.4/192k (same aliasing protection, no wasted CPU)
        osStages = sr < 60000.0 ? 3 : (sr < 120000.0 ? 2 : 1);
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            (size_t) channels, osStages,
            juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        oversampler->initProcessing ((size_t) maxBlock);

        // dry path: identical oversampling filters (no saturation) -> same latency and phase
        dryOversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            (size_t) channels, osStages,
            juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        dryOversampler->initProcessing ((size_t) maxBlock);
        jassert (std::abs (dryOversampler->getLatencyInSamples() - oversampler->getLatencyInSamples()) < 1.0e-6f);
        // each path's EQ + comp (the comps run oversampled; both strips always run, so the
        // latency never changes and Dry and Wet stay aligned)
        dryStrip.prepare (sr, channels, maxBlock);
        wetStrip.prepare (sr, channels, maxBlock);
        dryBuf.setSize (channels, maxBlock, false, true, true);
        scBuf.setSize (2, maxBlock, false, true, true);
        scRing.setSize (2, (int) std::ceil (oversampler->getLatencyInSamples()) + maxBlock + 8, false, true, true);
        scRing.clear(); scPos = 0;
        refBuf.setSize (channels, maxBlock, false, true, true);
        refRing.setSize (channels, wetStripLatency() + maxBlock + 8, false, true, true);

        ch.assign ((size_t) channels, Channel {});
        hpf[0].stage.prepare (sr, maxBlock, Coherent::Kind::highPass);      // 24 dB/oct
        hpf[1].stage.prepare (sr, maxBlock, Coherent::Kind::highPass12);    // 12 dB/oct
        hpf[2].stage.prepare (sr, maxBlock, Coherent::Kind::highPass6);     // 6 dB/oct
        hpf[3].stage.prepare (sr, maxBlock, Coherent::Kind::highPass36a);   // 36 dB/oct = [3] then [4]
        hpf[4].stage.prepare (sr, maxBlock, Coherent::Kind::highPass36b);
        keepBuf.setSize (channels, maxBlock, false, true, true);
        keepBuf2.setSize (channels, maxBlock, false, true, true);
        for (auto& c : ch)
        {
            c.hp1.setOnePoleHighPass (DriveMap::eq.hp1Fc, sr);
            c.hp2.setHighPass (DriveMap::eq.hpFc, DriveMap::eq.hpQ, sr);
            c.bump.setPeak (DriveMap::eq.bumpFc, DriveMap::eq.bumpDb, DriveMap::eq.bumpQ, sr);
            c.dip.setPeak (DriveMap::eq.dipFc, DriveMap::eq.dipDb, DriveMap::eq.dipQ, sr);
            c.dc.setHighPass (DriveMap::post.dcFc, DriveMap::post.dcQ, sr);
            c.inter.setHighPass (DriveMap::st1.hpFc, DriveMap::st1.hpQ,
                                 sr * (double) oversampler->getOversamplingFactor());
            c.inter2 = c.inter;   // the other types: the same coupling cap (their own copy)
            for (int k = 0; k < DryPhase::numSecondOrder; ++k)
                c.dryPhase[(size_t) k].setAllPass (DryPhase::secondOrder[k].fc, DryPhase::secondOrder[k].q, sr);
            // Keep lows: the tube path's fixed linear voicing (the interstage cap at base rate)
            c.kHp1 = c.hp1; c.kHp2 = c.hp2; c.kBump = c.bump; c.kDip = c.dip; c.kDc = c.dc;
            c.kInter.setHighPass (DriveMap::st1.hpFc, DriveMap::st1.hpQ, sr);
        }
        for (auto* k : { &kIn, &kOut })
            for (auto& c : *k)
            {
                c[0].setHighShelf (1681.974, 3.99984, 0.7071752, sr);   // BS.1770 pre-filter
                c[1].setHighPass (38.13547, 0.5003270, sr);             // BS.1770 RLB high-pass
            }
        knee1.build (DriveMap::st1.sharp);
        knee2.build (DriveMap::at (params.drive).sharp);
        if (kneeCache.empty())
        {
            kneeCache.resize (101);   // ~0.8 MB, built once
            for (int d = 0; d <= 100; ++d) kneeCache[(size_t) d].build (DriveMap::at ((float) d).sharp);
        }
        preEqF.prepare (sr, maxBlock);
        postEqF.prepare (sr, maxBlock);
        smEnvAmt.reset (sr, 0.05);

        smPre.reset (sr, 0.05);
        smPost.reset (sr, 0.05);
        smOut.reset (sr, 0.05);
        smIn.reset (sr, 0.05);
        smMixW.reset (sr, 0.03);
        smMixD.reset (sr, 0.03);
        smDrive.reset (sr, 0.05);
        smDensity.reset (sr, 0.05);
        smEven.reset (sr, 0.05);
        smOdd.reset (sr, 0.05);
        firstBlock = true;
        reset();
    }

    void reset()
    {
        if (oversampler) oversampler->reset();
        if (dryOversampler) dryOversampler->reset();
        dryStrip.reset();
        wetStrip.reset();
        fastAuto = 0.0f;
        for (auto& c : ch)
        {
            c.hp1.reset(); c.hp2.reset(); c.bump.reset(); c.dip.reset();
            c.dc.reset(); c.inter.reset(); c.inter2.reset(); c.ts.reset();
            for (auto& f : c.dryPhase) f.reset();
        }
        for (auto& h : hpf) h.reset();
        for (auto& c : ch) c.resetKeep();
        keepMix = params.keepLows ? 1.0f : 0.0f;
        oddMakeup = 1.0f;
        oddPowAvg = refPowAvg = 0.0f;
        curType = oldType = juce::jlimit (0, (int) DriveTypes::count - 1, params.type);
        typeFade = 0.0f;
        memSnap = lowsSnap = true;
        for (auto* k : { &kIn, &kOut }) for (auto& c : *k) { c[0].reset(); c[1].reset(); }
        inShort = outShort = inBlock = inLong = outLong = 0.0f;
        autoGainDb = autoApplied = 0.0f;
        preEqF.reset(); postEqF.reset(); preEqF.snap(); postEqF.snap();
        envLin = 0.0f; envAvgDb = -100.0f; envOffset = 0.0f; sampleCount = 0;
        smEnvAmt.setCurrentAndTargetValue (params.envAmount);
        deltaMix = 0.0f; refStale = true;
    }

    // tube-stage oversampling + the channel strips' colour oversampling (same on both paths)
    int getLatencySamples() const
    {
        return (oversampler ? (int) std::round (oversampler->getLatencyInSamples()) : 0) + wetStripLatency();
    }
    int wetStripLatency() const { return wetStrip.getLatencySamples(); }

    void setParams (const Params& p)
    {
        params = p;
        smDrive.setTargetValue (p.drive);
        smDensity.setTargetValue (p.density);
        smEven.setTargetValue (p.even);
        smOdd.setTargetValue (p.odd);
        smOut.setTargetValue (juce::Decibels::decibelsToGain (p.outputDb));
        smIn.setTargetValue (juce::Decibels::decibelsToGain (p.inputDb));
        // (the Mix gains get their targets in processChunk: soloing an EQ band can borrow them)
    }

    // sc: the external sidechain, same length as block (nullptr = nothing connected)
    void process (juce::dsp::AudioBlock<float>& block, const juce::dsp::AudioBlock<float>* sc = nullptr)
    {
        // The envelope follower moves Drive; run in short chunks while it's active so the
        // movement is smooth whatever the host's buffer size.
        // Chunks sit on a fixed grid of the running sample count, so the follower updates at
        // the same moments whatever buffer size the host uses (realtime and bounces match).
        const int total = (int) block.getNumSamples();
        const bool chunked = std::abs (params.envAmount) > 0.01f || std::abs (envOffset) > 0.01f;
        if (! chunked) { processChunk (block, sc); sampleCount += total; return; }
        for (int start = 0; start < total;)
        {
            const int len = juce::jmin (total - start, kEnvChunk - (int) (sampleCount % kEnvChunk));
            auto sub = block.getSubBlock ((size_t) start, (size_t) len);
            if (sc != nullptr) { const auto scSub = sc->getSubBlock ((size_t) start, (size_t) len); processChunk (sub, &scSub); }
            else processChunk (sub, nullptr);
            start += len;
            sampleCount += len;
        }
    }

    void processChunk (juce::dsp::AudioBlock<float>& block, const juce::dsp::AudioBlock<float>* scIn)
    {
        const int n = (int) block.getNumSamples();
        const int nch = juce::jmin ((int) block.getNumChannels(), channels);
        if (n == 0) return;
        // the sidechain, delayed by the tube stage's oversampling so it meets the audio in time at the strips
        juce::dsp::AudioBlock<float> scBlock = juce::dsp::AudioBlock<float> (scBuf).getSubBlock (0, (size_t) n);
        if (scIn != nullptr)
        {
            const int len = scRing.getNumSamples(), d = (int) std::round (oversampler->getLatencyInSamples());
            for (int c = 0; c < 2; ++c)
            {
                const auto* x = scIn->getChannelPointer ((size_t) juce::jmin (c, (int) scIn->getNumChannels() - 1));
                auto* ring = scRing.getWritePointer (c);
                auto* y = scBlock.getChannelPointer ((size_t) c);
                for (int i = 0; i < n; ++i)
                {
                    const int w = (scPos + i) % len;
                    ring[w] = x[i];
                    y[i] = ring[(w - d + len) % len];
                }
            }
            scPos = (scPos + n) % len;
            tapSc.push (scBlock);
        }
        const auto* sc = scIn != nullptr ? &scBlock : nullptr;
        scPresent.store (sc != nullptr);
        measureLoudness (block, nch, n, true);   // input loudness, before anything touches it
        if (firstBlock) smIn.setCurrentAndTargetValue (smIn.getTargetValue());
        if (smIn.isSmoothing() || std::abs (smIn.getTargetValue() - 1.0f) > 1.0e-6f)
        {
            for (int c = 0; c < nch; ++c)   // input trim (auto gain still references the untrimmed input)
            {
                auto* x = block.getChannelPointer ((size_t) c);
                auto g = smIn;
                for (int i = 0; i < n; ++i) x[i] *= g.getNextValue();
            }
            smIn.skip (n);
        }
        storePeaks (block, nch, n, inPeak);      // input meter: what hits Glow after the Input trim
        followEnvelope (block, nch, n);          // envelope follower -> envOffset (Drive units)

        // Soloing an EQ band plays its path in full wherever the Mix is, then hands the Mix back
        const int bandSoloPath = eqSoloPath.load();   // 1 = Dry EQ, 2 = Wet EQ, 3 = pre EQ (wet path)
        const float userWet = juce::jlimit (0.0f, 1.0f, params.mix * 0.01f), userDry = 1.0f - userWet;
        smMixW.setTargetValue (bandSoloPath == 0 ? userWet : bandSoloPath == 1 ? 0.0f : 1.0f);
        smMixD.setTargetValue (bandSoloPath == 0 ? userDry : bandSoloPath == 1 ? 1.0f : 0.0f);

        if (firstBlock)
        {
            // start exactly at the current settings instead of ramping in from defaults
            smDrive.setCurrentAndTargetValue (params.drive);
            smDensity.setCurrentAndTargetValue (params.density);
            smEven.setCurrentAndTargetValue (params.even);
            smOdd.setCurrentAndTargetValue (params.odd);
            smOut.setCurrentAndTargetValue (smOut.getTargetValue());
            smMixW.setCurrentAndTargetValue (smMixW.getTargetValue());
            smMixD.setCurrentAndTargetValue (smMixD.getTargetValue());
        }
        for (auto* st : { &params.dry, &params.wet }) { st->mute = st->solo = false; st->audible = true; st->levelDb = 0.0f; }
        // the Mix: a path it has fully faded out is switched off (no CPU, no phase-locking)
        // (not one that only a solo has faded out: it has to be there, settled, when the solo ends)
        if (userDry <= 1.0e-6f && smMixD.getTargetValue() <= 1.0e-6f && ! smMixD.isSmoothing()) params.dry.levelDb = ChannelStrip::kOffDb;
        if (userWet <= 1.0e-6f && smMixW.getTargetValue() <= 1.0e-6f && ! smMixW.isSmoothing()) params.wet.levelDb = ChannelStrip::kOffDb;

        // This block's filter plans. Both paths read the same plans, so every filter and its
        // all-pass twin move (and switch in/out) in lockstep.
        // Phase-locking costs time smear (an all-pass on the whole output), so filters only do it
        // when the other path is actually audible. Linked pairs never need it: an ordinary EQ
        // followed by its exact inverse has zero net phase shift by itself.
        const bool dryHeard = dryStrip.isActive (params.dry), wetHeard = wetStrip.isActive (params.wet);
        // HPF: one stage per slope; switching slope glides one out and the other in (no click)
        {
            const bool on = params.hpfHz >= kHpfMinHz - 0.5f;
            const int sl = juce::jlimit (0, 3, params.hpfSlope);
            hpf[0].stage.plan (on && sl == 2, params.hpfHz, 0.0f, 0.70710678f, n);
            hpf[1].stage.plan (on && sl == 1, params.hpfHz, 0.0f, 0.70710678f, n);
            hpf[2].stage.plan (on && sl == 0, params.hpfHz, 0.0f, 0.70710678f, n);
            hpf[3].stage.plan (on && sl == 3, params.hpfHz, 0.0f, 0.70710678f, n);
            hpf[4].stage.plan (on && sl == 3, params.hpfHz, 0.0f, 0.70710678f, n);
        }
        const bool hpfBusy = std::any_of (hpf.begin(), hpf.end(), [] (const Hpf& h) { return h.stage.busy(); });
        // Keep lows: fades in/out over 20 ms; only does anything while the HPF is in
        const bool keepWanted = params.keepLows && hpfBusy;
        const bool needKeep = keepWanted || keepMix > 0.0f;
        // EQ band solo (Shift on an EQ point): only the path that EQ is on is heard
        if (bandSoloPath == 1) params.wet.audible = false;
        if (bandSoloPath == 2 || bandSoloPath == 3) params.dry.audible = false;
        // expanded pre-saturation EQ, and (Link) its mirror image after the tubes
        // phase-locked whenever another path meets this one: the dry path, or Keep Lows' clean
        // lows (added back to the wet path, so they need the EQ's phase too)
        preEqF.plan (params.preEq, true, n, (dryHeard || needKeep) && ! params.preEqLink);
        {
            EqSettings mirror = params.preEq;
            mirror.on = params.preEq.on && params.preEqLink;
            for (auto& gdb : mirror.gain) gdb = -gdb;
            postEqF.plan (mirror, true, n, false);   // linked pair: ordinary filters, exact inverse
        }
        const bool dryActive = dryHeard;

        // dry path: copy of the input through the same oversampling filters + phase-match all-passes
        // (also run while Keep lows needs that clean, time-aligned copy)
        auto dry = juce::dsp::AudioBlock<float> (dryBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) n);
        auto lows = juce::dsp::AudioBlock<float> (keepBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) n);
        // Delta needs that copy too, as its reference, whether or not the Mix lets it through
        const bool needRef = deltaOn.load() || deltaMix > 0.0f;
        auto ref = juce::dsp::AudioBlock<float> (refBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) n);
        const bool cleanChain = dryActive || needKeep || needRef;
        if (cleanChain)
        {
            if (dryStale)   // Mix just came off 100 %: start the dry filters from a clean state
            {
                dryOversampler->reset();
                for (auto& c : ch) for (auto& f : c.dryPhase) f.reset();
                for (auto& h : hpf) h.ap.reset();
                preEqF.resetAllpass(); postEqF.resetAllpass();
                dryStale = false;
            }
            if (needKeep && keepStale)   // Keep lows just came in: clean filter state (it fades in)
            {
                for (auto& h : hpf) { h.keepMain.reset(); h.keepAp.reset(); }
                preEqF.resetKeepAllpass();
                for (auto& c : ch) c.resetKeep();
                keepStale = false;
            }
            dry.copyFrom (block.getSubsetChannelBlock (0, (size_t) nch));
            dryOversampler->processSamplesUp (dry);
            dryOversampler->processSamplesDown (dry);
            if (needKeep)
            {
                // the clean lows: tube path's fixed voicing, then (HPF all-pass) - (HPF)
                auto lowsM = juce::dsp::AudioBlock<float> (keepBuf2).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) n);
                lows.copyFrom (dry);
                for (int c = 0; c < nch; ++c)
                {
                    auto* l = lows.getChannelPointer ((size_t) c);
                    auto& s = ch[(size_t) c];
                    for (int i = 0; i < n; ++i)
                    {
                        double v = l[i];
                        v = s.kHp1.process (v); v = s.kHp2.process (v); v = s.kBump.process (v); v = s.kDip.process (v);
                        v = s.kInter.process (v); v = s.kDc.process (v);
                        l[i] = (float) v;
                    }
                }
                lowsM.copyFrom (lows);
                for (auto& h : hpf)
                    if (h.stage.busy())
                    {
                        h.keepAp.process (h.stage, lows);
                        h.keepMain.process (h.stage, lowsM);
                    }
                lows.subtract (lowsM);
                // the pre-sat EQ's phase (its all-pass, flat level): the clean lows stay in
                // phase with the EQ'd wet path where the two overlap
                preEqF.allpassOnKeepPath (lows);
            }
            else keepStale = true;
            for (int c = 0; c < nch; ++c)
            {
                auto* d = dry.getChannelPointer ((size_t) c);
                auto& s = ch[(size_t) c];
                for (int i = 0; i < n; ++i)
                {
                    double v = d[i];
                    for (auto& f : s.dryPhase) v = f.process (v);
                    d[i] = (float) v;
                }
            }
            // the wet path's HPF and EQs, as all-passes
            for (auto& h : hpf) if (h.stage.busy()) h.ap.process (h.stage, dry);
            preEqF.allpassOnOtherPath (dry);
            postEqF.allpassOnOtherPath (dry);
            if (needRef) ref.copyFrom (dry);
            if (! dryActive) dry.clear();
        }
        else
        {
            dry.clear();
            dryStale = true;
            keepStale = true;
        }

        // drive/density are smoothed per block; gains are ramped per sample
        const float driveNow = juce::jlimit (0.0f, 100.0f, smDrive.skip (n) + envOffset);
        modDrive.store (driveNow);
        const auto shape = DriveMap::at (driveNow);
        // while the follower moves Drive, use the pre-built curve for the nearest Drive step
        // (rebuilding the curve every few ms would cost a lot of CPU for an inaudible gain)
        const bool envOn = std::abs (envOffset) > 0.0f;
        const KneeTable& kneeOut = envOn ? kneeCache[(size_t) juce::jlimit (0, 100, (int) std::lround (driveNow))] : knee2;
        // Density scales how hard the input stage is hit: 50 % = as measured,
        // 100 % = +12 dB hotter (more lopsided, more "breathing"), 0 % = clean input stage.
        const float densityNow = smDensity.skip (n);
        const float dn = densityNow / 50.0f;
        const float amount = juce::jmax (dn * dn, 1.0e-3f);
        const float k1 = DriveMap::st1.inGain * amount;   // into the input stage
        const float k1inv = 1.0f / k1;                     // and back to unity
        // Even: scale of each stage's even-symmetric part (1 = as measured, 0 = none, 3 = 3x)
        const float ev = smEven.skip (n);
        const float evenGain = ev <= 50.0f ? ev / 50.0f : 1.0f + 2.0f * (ev - 50.0f) / 50.0f;
        // Odd: extra/less drive into the output stage, with the same auto-gain law as Drive
        // (measured on the reference: output drops ~0.42 dB per dB of drive)
        const float oddDb = 12.0f * (smOdd.skip (n) - 50.0f) / 50.0f;
        // Odd auto-gain is adaptive (see the oversampled loop): it keeps the loudness equal to
        // what the output stage gives at the nominal Odd setting, whatever the material.
        const bool oddActive = std::abs (oddDb) > 1.0e-4f || std::abs (oddMakeup - 1.0f) > 1.0e-4f;
        const float oddInv = juce::Decibels::decibelsToGain (-oddDb);
        // ---- drive type: a switch crossfades the old core into the new one (25 ms) ----
        const int wantType = juce::jlimit (0, (int) DriveTypes::count - 1, params.type);
        auto typePreDb = [&] (int t) { return t == DriveTypes::tube ? shape.preDb : TypeMap::preDb (t, driveNow); };
        auto typePostDb = [&] (int t) { return t == DriveTypes::tube ? shape.postDb : TypeMap::postDb (t, driveNow); };
        // (a switch that arrives mid-crossfade waits until it's done: <= 25 ms)
        if (wantType != curType && ! firstBlock && typeFade <= 0.0f)
        {
            // the outgoing core keeps its own gain staging while it fades out. The output gain
            // (after the downsampling) glides to the new type's; inside the oversampled loop both
            // cores are blended in final-output units and the glide is divided back out, so the
            // oversampled signal never steps (a step there would ring through the filters).
            oldType = curType;
            oldG = smPre.getCurrentValue();
            oldP = smPost.getCurrentValue();
            curType = wantType;
            typeFade = 1.0f;
            postComp = true;
            for (auto& c : ch) c.ts.resetType (curType);   // (every core's filters run warm all the time)
            oddMakeup = 1.0f;   // the Odd auto-gain re-learns for the new core
            oddPowAvg = refPowAvg = 0.0f;
            smPre.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (typePreDb (curType) + oddDb));
        }
        else if (firstBlock) curType = oldType = wantType;
        smPre.setTargetValue (juce::Decibels::decibelsToGain (typePreDb (curType) + oddDb));
        smPost.setTargetValue (juce::Decibels::decibelsToGain (typePostDb (curType)) * oddMakeup);
        if (firstBlock)
        {
            smPre.setCurrentAndTargetValue (smPre.getTargetValue());
            smPost.setCurrentAndTargetValue (smPost.getTargetValue());
            firstBlock = false;
        }

        // ---- base rate: pre-EQ ----
        auto wetIn = block.getSubsetChannelBlock (0, (size_t) nch);
        tapPreIn.push (wetIn);
        for (auto& h : hpf) if (h.stage.busy()) h.main.process (h.stage, wetIn);
        preEqF.process (wetIn);
        tapPreOut.push (wetIn);   // what goes into the tubes
        for (int c = 0; c < nch; ++c)
        {
            auto* x = block.getChannelPointer ((size_t) c);
            auto& s = ch[(size_t) c];
            for (int i = 0; i < n; ++i)
            {
                double v = (double) x[i];
                v = s.hp1.process (v);
                v = s.hp2.process (v);
                v = s.bump.process (v);
                v = s.dip.process (v);
                x[i] = (float) v;
            }
        }
        // ---- oversampled nonlinearity ----
        const float g0 = smPre.getCurrentValue();
        smPre.skip (n);
        const float g1 = smPre.getCurrentValue();
        auto up = oversampler->processSamplesUp (block);
        const int nu = (int) up.getNumSamples();
        const float gStep = (g1 - g0) / (float) nu;
        if (! envOn && knee2.needs (shape.sharp)) knee2.build (shape.sharp);   // only while Drive moves
        double powOdd = 0.0, powRef = 0.0;   // block energy: actual vs nominal-Odd output stage
        float sumDist = 0.0f, sumOut = 0.0f; // for the glow meter: distortion vs clean-signal energy
        if (postComp && ! smPost.isSmoothing() && typeFade <= 0.0f) postComp = false;
        {   // magnetic memory on/off glides over ~30 ms
            const float want = params.magMemory ? 1.0f : 0.0f;
            memNow = memSnap ? want : want + (memNow - want) * std::exp (-(float) n / (0.03f * (float) sr));
            memSnap = false;
            if (std::abs (memNow - want) < 1.0e-3f) memNow = want;
        }
        const bool otherTypes = curType != DriveTypes::tube || typeFade > 0.0f || postComp;
        // the output gain over this block (for the switch compensation)
        const float pStart = smPost.getCurrentValue();
        float pEnd = pStart;
        { auto cp = smPost; cp.skip (n); pEnd = cp.getCurrentValue(); }
        const float pTarget = smPost.getTargetValue();
        const float fadeStart = typeFade;
        const auto typeSet = DriveTypes::settingsFor (densityNow, sr * (double) oversampler->getOversamplingFactor());
        if (otherTypes)
            processOtherTypes (up, nch, nu, g0, gStep, k1, k1inv, kneeOut, shape, evenGain, oddActive, oddInv,
                               densityNow, pStart, pEnd, pTarget, powOdd, powRef, sumDist, sumOut);
        else
        for (int c = 0; c < nch; ++c)
        {
            auto* u = up.getChannelPointer ((size_t) c);
            auto& s = ch[(size_t) c];
            float g = g0;
            for (int i = 0; i < nu; ++i, g += gStep)
            {
                {   // keep the other types' filters warm (they don't touch this path's output)
                    const float v2 = (float) s.inter2.process ((double) u[i]);
                    s.ts.update (typeSet, v2);
                }
                // input stage: unity for small signals, bends lopsidedly when hit hard
                const float w = stage (u[i] * k1, knee1, DriveMap::st1.asym, DriveMap::st1.k2, evenGain);
                // coupling cap: its DC shift is what makes hot passages clip lopsided,
                // and its recovery is the ~half-second "breathing" after loud hits
                const float v = (float) s.inter.process ((double) w) * k1inv;
                // drive into the output stage
                const float y = stage (v * g, kneeOut, shape.asym, shape.k2, evenGain);
                if (oddActive && (i & 3) == 0)
                {
                    // silent reference: the output stage at nominal Odd. Only a loudness estimate
                    // is needed, so every 4th oversampled sample is plenty.
                    const float yRef = stage (v * g * oddInv, kneeOut, shape.asym, shape.k2, evenGain);
                    powOdd += (double) y * y;
                    powRef += (double) yRef * yRef;
                }
                // how hard the tubes are working: what both stages add on top of a clean
                // (linear) path, in this oversampled sample. Feeds the Drive glow.
                const float dist = (y - v * g) + g * (w - u[i] * k1) * k1inv;
                sumDist += dist * dist;
                const float lin = v * g;   // what a clean (unsaturated) path would put out
                sumOut += lin * lin;
                u[i] = y;
            }
        }
        oversampler->processSamplesDown (block);
        if (sumOut > 1.0e-9f)
        {
            const float ratio = juce::jmin (1.0f, sumDist / sumOut);   // 0 = clean ... 1 = completely crushed
            float prev = drivenMeter.load();
            while (ratio > prev && ! drivenMeter.compare_exchange_weak (prev, ratio)) {}
        }

        if (oddActive)
        {
            // ~0.5 s loudness averages, stereo-linked; makeup = how much the Odd setting
            // changed the level. Holds its value through silence.
            const float a = std::exp (-(float) nu / (0.5f * (float) (sr * (double) oversampler->getOversamplingFactor())));
            oddPowAvg = a * oddPowAvg + (1.0f - a) * (float) powOdd;
            refPowAvg = a * refPowAvg + (1.0f - a) * (float) powRef;
            if (oddPowAvg > 1.0e-12f && refPowAvg > 1.0e-12f)
                oddMakeup = juce::jlimit (0.25f, 4.0f, std::sqrt (refPowAvg / oddPowAvg));   // +/-12 dB max
            if (std::abs (oddDb) <= 1.0e-4f && std::abs (oddMakeup - 1.0f) < 2.0e-3f)
            {
                oddMakeup = 1.0f;   // back at nominal: settle exactly, drop the extra path
                oddPowAvg = refPowAvg = 0.0f;
            }
        }

        // ---- base rate: DC block, output staging, Link mirror ----
        const float p0 = smPost.getCurrentValue();
        for (int c = 0; c < nch; ++c)
        {
            auto* y = block.getChannelPointer ((size_t) c);
            auto& s = ch[(size_t) c];
            auto g = smPost;
            for (int i = 0; i < n; ++i)
            {
                y[i] = (float) (s.dc.process ((double) y[i]) * g.getNextValue());
            }
        }
        smPost.skip (n);
        const float p1 = smPost.getCurrentValue();
        postEqF.process (wetIn);

        // Keep lows: add the clean lows back at the tube path's small-signal gain (in x out
        // staging), so a clean signal comes out flat
        if (needKeep)
        {
            const float target = keepWanted ? 1.0f : 0.0f;
            const float step = (float) (1.0 / (0.02 * sr)) * (target > keepMix ? 1.0f : -1.0f);
            const float k0 = keepMix;
            float kEnd = k0;
            // IRON's Odd pushes only the core and never reaches its clean gain (see DriveTypes::process),
            // so it has to come back out here. Otherwise the lows return up to 12 dB too quiet or too loud.
            // Up to v0.1.33 it didn't; ironLowsMatch off keeps that for the sessions made with it.
            const float want = params.ironLowsMatch ? 1.0f : 0.0f;
            lowsMatch = lowsSnap ? want : want + (lowsMatch - want) * std::exp (-(float) n / (0.03f * (float) sr));
            if (std::abs (lowsMatch - want) < 1.0e-3f) lowsMatch = want;
            const float clean1 = lowsMatch >= 1.0f ? oddInv : lowsMatch <= 0.0f ? 1.0f : 1.0f + lowsMatch * (oddInv - 1.0f);
            const float clean0 = lowsSnap ? clean1 : ironClean;
            ironClean = clean1;
            lowsSnap = false;
            for (int c = 0; c < nch; ++c)
            {
                auto* y = block.getChannelPointer ((size_t) c);
                const auto* l = lows.getChannelPointer ((size_t) c);
                float km = k0;
                for (int i = 0; i < n; ++i)
                {
                    km = target > km ? juce::jmin (target, km + step) : juce::jmax (target, km + step);
                    const float t = (float) (i + 1) / (float) n;
                    const float iron = clean0 + (clean1 - clean0) * t;
                    const float cleanCur = curType == DriveTypes::iron ? iron : 1.0f, cleanOld = oldType == DriveTypes::iron ? iron : 1.0f;
                    float gw = (g0 + (g1 - g0) * t) * cleanCur * (p0 + (p1 - p0) * t);
                    if (postComp)   // after a type switch: blend the two cores' clean gains like the cores
                    {
                        const float fd = fadeStart + (typeFade - fadeStart) * t;
                        gw = fd * oldG * cleanOld * oldP + (1.0f - fd) * (g0 + (g1 - g0) * t) * cleanCur * pTarget;
                    }
                    y[i] += km * gw * l[i];
                }
                kEnd = km;
            }
            keepMix = kEnd;
        }
        else lowsSnap = true;

        // each path's EQ + comp, then the Mix (a dry path the Mix has faded out costs nothing)
        auto wetBlock = block.getSubsetChannelBlock (0, (size_t) nch);
        wetStrip.planEq (params.wet, wetHeard, wetBlock, sc, dryHeard);
        dryStrip.planEq (params.dry, dryActive, dry, sc, wetHeard);
        wetStrip.process (wetBlock, params.wet, dryStrip, sc);
        dryStrip.process (dry, params.dry, wetStrip, sc);
        // Mix: linear crossfade (the paths are phase-locked copies, so equal-power would bump the middle)
        {
            const bool moving = smMixW.isSmoothing();
            for (int c = 0; c < nch; ++c)
            {
                auto* w = wetBlock.getChannelPointer ((size_t) c);
                auto* d = dry.getChannelPointer ((size_t) c);
                auto gw = smMixW, gd = smMixD;
                if (moving)
                    for (int i = 0; i < n; ++i) { w[i] *= gw.getNextValue(); d[i] *= gd.getNextValue(); }
                else
                {
                    const float a = gw.getTargetValue(), b = gd.getTargetValue();
                    if (! juce::exactlyEqual (a, 1.0f)) for (int i = 0; i < n; ++i) w[i] *= a;
                    if (! juce::exactlyEqual (b, 1.0f)) for (int i = 0; i < n; ++i) d[i] *= b;
                }
            }
            smMixW.skip (n);
            smMixD.skip (n);
        }
        if (testSolo == 2) wetBlock.copyFrom (dry);    // measurement hook (render tool only)
        else if (testSolo != 1) wetBlock.add (dry);


        // auto gain: always measured (so switching it on lands on the right level at once),
        // applied only when enabled. Then the Output trim on top.
        measureLoudness (block, nch, n, false);
        const float autoTarget = params.autoGain ? autoGainDb : 0.0f;
        const float a0 = autoApplied;
        autoApplied = autoTarget + (autoApplied - autoTarget) * std::exp (-(float) n / (0.05f * (float) sr));   // ~50 ms
        if (std::abs (autoApplied - autoTarget) < 1.0e-3f) autoApplied = autoTarget;
        const bool autoMoving = std::abs (a0) > 0.0f || std::abs (autoApplied) > 0.0f;
        const float ga0 = juce::Decibels::decibelsToGain (a0), ga1 = juce::Decibels::decibelsToGain (autoApplied);
        const float gaStep = (ga1 - ga0) / (float) n;
        for (int c = 0; c < nch; ++c)
        {
            auto* y = block.getChannelPointer ((size_t) c);
            auto g = smOut;
            if (autoMoving)
            {
                float ga = ga0;
                for (int i = 0; i < n; ++i) { ga += gaStep; y[i] *= g.getNextValue() * ga; }
            }
            else
                for (int i = 0; i < n; ++i) y[i] *= g.getNextValue();
        }
        smOut.skip (n);
        autoMeter.store (params.autoGain ? autoApplied : 0.0f);
        if (needRef) applyDelta (block, ref, nch, n);
        else refStale = true;
        applyBandSolo (block, nch, n);
        applyBandMutes (block, nch, n);
        storePeaks (block, nch, n, outPeak);     // output meter
        if ((sampleCount + n) % kEnvChunk == 0) updateEnvOffset();
    }

    // UI: highest distortion-to-signal power ratio since the last call (then cleared)
    float takeDrivenness() { return drivenMeter.exchange (0.0f); }

    // UI: the auto gain currently applied, in dB (0 when off)
    float getAutoGainDb() const { return autoMeter.load(); }

    // A tube stage with its even-harmonic content scaled by evenGain.
    // evenGain == 1 is the plain stage (one evaluation); otherwise the curve is split into
    // odd and even parts:  odd = (f(u) - f(-u)) / 2,  even = (f(u) + f(-u)) / 2.
    static inline float stage (float u, const KneeTable& knee, float asym, float k2, float evenGain) noexcept
    {
        // the even-order bend is the same for u and -u, so it is computed once
        const float uu = u * u;
        const float bend = k2 * uu / std::sqrt (1.0f + uu * uu);
        const float a = clipStage (u + bend, knee, asym);
        if (std::abs (evenGain - 1.0f) < 1.0e-6f) return a;   // default: plain stage, one evaluation
        const float b = clipStage (-u + bend, knee, asym);     // f(-u)
        return 0.5f * (a - b) + evenGain * 0.5f * (a + b);
    }

    // Same curve as shapeStageExact(), with the knee read from the table.
    static inline float shapeStage (float u, const KneeTable& knee, float asym, float k2) noexcept
    {
        const float uu = u * u;
        return clipStage (u + k2 * uu / std::sqrt (1.0f + uu * uu), knee, asym);
    }

    static inline float clipStage (float v, const KneeTable& knee, float asym) noexcept
    {
        const float ceil = v >= 0.0f ? 1.0f - asym : 1.0f + asym;
        const float r = v / ceil;
        const float ar = std::abs (r);
        if (ar < 1.0e-9f) return v;
        if (ar <= 1.0f) return ceil * r * knee (ar);
        return ceil * (r > 0.0f ? 1.0f : -1.0f) * knee (1.0f / ar);
    }

    // One tube stage: bounded even-order bend (k2) then an asymmetric soft clip with
    // knee hardness 'sharp'. Mirrors the shaper in model/model.py exactly (reference version).
    static inline float shapeStageExact (float u, float sharp, float asym, float k2) noexcept
    {
        const float uu = u * u;
        const float v = u + k2 * uu / std::sqrt (1.0f + uu * uu);
        const float ceil = v >= 0.0f ? 1.0f - asym : 1.0f + asym;
        const float r = v / ceil;
        const float ar = std::abs (r);
        // r / (1 + |r|^s)^(1/s). Split at |r| = 1 so |r|^s can never overflow.
        if (ar < 1.0e-9f) return v;
        if (ar <= 1.0f)
            return ceil * r * std::pow (1.0f + std::pow (ar, sharp), -1.0f / sharp);
        const float sgn = r > 0.0f ? 1.0f : -1.0f;
        return ceil * sgn * std::pow (1.0f + std::pow (ar, -sharp), -1.0f / sharp);
    }

private:
    // Delta: what you hear minus what you would hear with Glow bypassed, so what's left is exactly
    // what the plug-in adds and takes away, level changes included (Auto Gain and Output too).
    // The reference is the clean input before the Input trim, delayed to match and given the phase
    // Glow itself runs at (the same all-passes that lock Dry to Wet). A plain copy of the input would
    // leave a lot of clean lows behind that differ only in phase.
    // The normal output is untouched: this only reads it, and only while Delta is on or fading.
    void applyDelta (juce::dsp::AudioBlock<float>& block, juce::dsp::AudioBlock<float>& ref, int nch, int n)
    {
        const float inv = 1.0f / juce::jmax (1.0e-3f, smIn.getCurrentValue());
        if (refStale)
        {
            wetStrip.resetReference(); dryStrip.resetReference();
            refRing.clear(); refPos = 0;
            refGain = inv;
            refWarm = (int) (0.06 * sr);   // its filters settle before it is let in
            refStale = false;
        }
        dryStrip.allpassOnReference (ref);
        wetStrip.allpassOnReference (ref);
        const bool want = deltaOn.load();
        const float step = (float) (1.0 / (0.02 * sr)) * (want ? 1.0f : -1.0f);
        const int len = refRing.getNumSamples(), d = wetStripLatency(), hold = want ? juce::jmin (n, refWarm) : 0;
        const float gStep = (inv - refGain) / (float) n, m0 = deltaMix;
        for (int c = 0; c < nch; ++c)
        {
            auto* y = block.getChannelPointer ((size_t) c);
            const auto* x = ref.getChannelPointer ((size_t) c);
            auto* ring = refRing.getWritePointer (c);
            float m = m0, g = refGain;
            for (int i = 0; i < n; ++i)
            {
                g += gStep;
                const int w = (refPos + i) % len;
                ring[w] = x[i] * g;
                if (i >= hold) m = juce::jlimit (0.0f, 1.0f, m + step);
                y[i] -= m * ring[(w - d + len) % len];
            }
            deltaMix = m;
        }
        refPos = (refPos + n) % len;
        refGain = inv;
        refWarm -= hold;
    }

    // The oversampled nonlinearity for the IRON / TAPE / DIODE types, and for any type
    // switch (old and new core run side by side for 25 ms and crossfade). Tube alone uses the
    // loop in process(), untouched.
    void processOtherTypes (juce::dsp::AudioBlock<float>& up, int nch, int nu, float g0, float gStep,
                            float k1, float k1inv, const KneeTable& kneeOut, const DriveMap::Shape& shape,
                            float evenGain, bool oddActive, float oddInv, float density,
                            float pStart, float pEnd, float pTarget, double& powOdd, double& powRef, float& sumDist, float& sumOut)
    {
        using namespace DriveTypes;
        const double fsOs = sr * (double) oversampler->getOversamplingFactor();
        auto set = settingsFor (density, fsOs);
        set.memory = memNow;
        const float oddLin = 1.0f / oddInv;   // the Odd gain inside the drive gain
        const bool diodeUsed = curType == diode || (typeFade > 0.0f && oldType == diode);
        if (diodeUsed && diodeKnee.needs (diodeSharp (density))) diodeKnee.build (diodeSharp (density));
        const float fadeStep = (float) (1.0 / (0.025 * fsOs));
        float fadeEnd = typeFade;
        for (int c = 0; c < nch; ++c)
        {
            auto* u = up.getChannelPointer ((size_t) c);
            auto& s = ch[(size_t) c];
            float g = g0, f = typeFade;
            const float pStep = (pEnd - pStart) / (float) nu;
            float pt = pStart;
            for (int i = 0; i < nu; ++i, g += gStep, pt += pStep)
            {
                const float ui = u[i];
                // the coupling cap: the tube path's sits after its input stage; the other
                // types have no input stage, so theirs sees the signal directly
                // both fronts and every core's filters always run, so a switch never wakes a cold filter
                const float wT = stage (ui * k1, knee1, DriveMap::st1.asym, DriveMap::st1.k2, evenGain);
                const float vT = (float) s.inter.process ((double) wT) * k1inv;
                const float v2 = (float) s.inter2.process ((double) ui);
                s.ts.update (set, v2);
                auto run = [&] (int t, float gain)
                {
                    if (t == tube) return stage (vT * gain, kneeOut, shape.asym, shape.k2, evenGain);
                    return DriveTypes::process (t, s.ts, set, diodeKnee, v2, gain, oddLin, evenGain);
                };
                float y = run (curType, g);
                const float lin = (curType == tube ? vT : v2) * (curType == iron ? g * oddInv : g);   // a clean path's output
                if (oddActive && (i & 3) == 0)
                {
                    const float yRef = curType == tube ? stage (vT * g * oddInv, kneeOut, shape.asym, shape.k2, evenGain)
                                                       : DriveTypes::peek (curType, s.ts, set, diodeKnee, v2, g, oddLin, oddInv, evenGain);
                    powOdd += (double) y * y;
                    powRef += (double) yRef * yRef;
                }
                const float dist = curType == tube ? (y - lin) + g * (wT - ui * k1) * k1inv : y - lin;
                sumDist += dist * dist;
                sumOut += lin * lin;
                if (postComp)
                {
                    // final-output units / the gliding output gain (see the switch in process())
                    const float inv = 1.0f / pt;
                    y *= pTarget * inv;
                    if (f > 0.0f)
                    {
                        const float yo = run (oldType, oldG) * oldP * inv;
                        y = yo + (y - yo) * (1.0f - f);
                        f = juce::jmax (0.0f, f - fadeStep);
                    }
                }
                u[i] = y;
            }
            fadeEnd = f;
        }
        typeFade = fadeEnd;
    }

    size_t osStages = 3;   // set in prepare() from the sample rate

    // Loudness for auto gain: K-weighted (ITU BS.1770 curve: ~+4 dB above 1.5 kHz, rolled off
    // below ~40 Hz), mean square over ~3 s. Only updated while both input and output are
    // actually playing, so silence, fades and muting both paths never drag the gain around.
    // block peak per channel into a meter (keeps the highest until the UI takes it)
    static void storePeaks (const juce::dsp::AudioBlock<float>& block, int nch, int n, std::array<std::atomic<float>, 2>& m)
    {
        for (int c = 0; c < juce::jmin (nch, 2); ++c)
        {
            const auto* x = block.getChannelPointer ((size_t) c);
            float pk = 0.0f;
            for (int i = 0; i < n; ++i) pk = juce::jmax (pk, std::abs (x[i]));
            if (nch == 1) { if (pk > m[1].load()) m[1].store (pk); }
            if (pk > m[(size_t) c].load()) m[(size_t) c].store (pk);
        }
    }

    void measureLoudness (const juce::dsp::AudioBlock<float>& block, int nch, int n, bool isInput)
    {
        double sum = 0.0;
        nch = juce::jmin (nch, 2);
        for (int c = 0; c < nch; ++c)
        {
            auto& k = isInput ? kIn[(size_t) c] : kOut[(size_t) c];
            const auto* x = block.getChannelPointer ((size_t) c);
            for (int i = 0; i < n; ++i)
            {
                const double v = k[1].process (k[0].process ((double) x[i]));
                sum += v * v;
            }
        }
        const float ms = (float) (sum / (double) (n * juce::jmax (1, nch)));
        const float aShort = std::exp (-(float) n / (0.4f * (float) sr));
        float& st = isInput ? inShort : outShort;
        st = aShort * st + (1.0f - aShort) * ms;
        if (isInput) { inBlock = ms; return; }

        // Auto Gain re-matches quickly (0.3 s window instead of 3 s) for a second after you turn a
        // knob that changes the level (the editor asks for it), so it doesn't lag behind the knob.
        // Host automation doesn't trigger it, so automated moves keep the slow, steady match.
        if (autoRematch.exchange (false)) fastAuto = 1.0f;
        fastAuto = juce::jmax (0.0f, fastAuto - (float) n / (float) sr);
        constexpr float kGate = 1.0e-7f;   // -70 dB: below this, hold
        // (a soloed EQ band is only for listening: Auto Gain keeps the match it had, so nothing jumps when it ends)
        const bool soloing = eqSoloPath.load() > 0 || soloMix > 0.0f;
        if (! soloing && inShort > kGate && outShort > kGate)
        {
            const float aLong = std::exp (-(float) n / ((fastAuto > 0.0f ? 0.3f : 3.0f) * (float) sr));
            if (inLong <= 0.0f || outLong <= 0.0f) { inLong = inShort; outLong = outShort; }   // first sound: start there
            inLong = aLong * inLong + (1.0f - aLong) * inBlock;
            outLong = aLong * outLong + (1.0f - aLong) * ms;
            autoGainDb = juce::jlimit (-18.0f, 18.0f, 10.0f * std::log10 (inLong / outLong));
        }
    }

    // Envelope follower: a peak follower on the input (stereo-linked) with attack/release set
    // by Speed, compared with the material's own ~3 s average level. Rising above that average
    // adds Drive (positive Amount) or takes it away (negative): 4 Drive units per dB at 100 %,
    // capped at +/-50. The knob is the resting point; relative to the average, so it works the
    // same whatever the track level.
    void followEnvelope (const juce::dsp::AudioBlock<float>& block, int nch, int n)
    {
        const float sp = juce::jlimit (0.0f, 1.0f, params.envSpeed / 100.0f);
        const float atkMs = 60.0f * std::pow (1.0f / 60.0f, sp);    // 60 ms (slow) .. 1 ms (fast)
        const float relMs = 1500.0f * std::pow (25.0f / 1500.0f, sp); // 1.5 s .. 25 ms
        const float aA = std::exp (-1.0f / (atkMs * 0.001f * (float) sr));
        const float aR = std::exp (-1.0f / (relMs * 0.001f * (float) sr));
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            for (int c = 0; c < nch; ++c) x = juce::jmax (x, std::abs (block.getSample (c, i)));
            envLin = x > envLin ? aA * envLin + (1.0f - aA) * x : aR * envLin + (1.0f - aR) * x;
        }
    }

    // Once per 64-sample grid point (after that chunk is processed): the new Drive offset,
    // used from the next chunk on. Fixed grid = same result at any host buffer size.
    void updateEnvOffset()
    {
        smEnvAmt.setTargetValue (params.envAmount);
        const float amt = smEnvAmt.skip (kEnvChunk);
        const float envDb = juce::Decibels::gainToDecibels (envLin, -100.0f);
        if (envDb > -60.0f)   // average only while there's signal (holds through silence)
        {
            const float aAvg = std::exp (-(float) kEnvChunk / (3.0f * (float) sr));
            envAvgDb = envAvgDb < -90.0f ? envDb : aAvg * envAvgDb + (1.0f - aAvg) * envDb;
        }
        // The Drive knob is the floor (positive Amount) or ceiling (negative): the follower only
        // pushes away from it on the moments that rise above the material's average, and comes
        // back to exactly the knob setting, never past it.
        const float rise = juce::jmax (0.0f, envDb - envAvgDb);
        envOffset = (std::abs (amt) < 0.01f || envAvgDb < -90.0f || envDb < -60.0f) ? 0.0f
                    : juce::jlimit (-50.0f, 50.0f, amt / 100.0f * 4.0f * rise);
    }

public:
    float getModulatedDrive() const { return modDrive.load(); }   // UI: Drive incl. envelope
private:

    // EQ band solo: while you hold Shift on an EQ point, the output is band-passed to that
    // band's region (bell: band-pass at its exact frequency and Q; low shelf: low-pass; high shelf:
    // high-pass) so you hear exactly what it's working on. Fades in/out over 20 ms.
    // which part of the spectrum a band works on: 1 = below its frequency, 2 = above it, 0 = around it
    static int bandSide (const EqSettings& e, int b)
    {
        const int t = e.typeOf (b);
        return t == BandType::lowShelf || t == BandType::lowCut12 || t == BandType::lowCut24 ? 1
             : t == BandType::highShelf || t == BandType::highCut12 || t == BandType::highCut24 ? 2 : 0;
    }
    void applyBandMutes (juce::dsp::AudioBlock<float>& block, int nch, int n)
    {
        const int packed = eqMutes.load(), path = packed / 256, mask = packed & 255;
        if (path > 0) mutePath = path;   // (stays known while the last one fades out)
        const EqSettings& e = mutePath == 1 ? params.dry.eq : mutePath == 2 ? params.wet.eq : params.preEq;
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            auto& mu = mutes[(size_t) b];
            const bool want = (mask >> b & 1) != 0;
            if (! want && mu.mix <= 0.0f) continue;
            const double f = juce::jlimit (20.0, 0.45 * sr, (double) e.freq[b]), q = juce::jlimit (0.1, 10.0, (double) e.q[b]);
            const int kind = bandSide (e, b);
            Biquad proto;   // what's left without the band: below a high shelf, above a low one, around a bell
            if (kind == 1)      proto.setHighPass (f, 0.70710678, sr);
            else if (kind == 2) proto.setLowPass (f, 0.70710678, sr);
            else                proto.setBandPass (f, q, sr);
            for (auto& c : mu.f) for (auto& bq : c)
            {
                bq.b0 = proto.b0; bq.b1 = proto.b1; bq.b2 = proto.b2; bq.a1 = proto.a1; bq.a2 = proto.a2;
                if (mu.mix <= 0.0f) bq.reset();
            }
            const float step = (float) (1.0 / (0.02 * sr)) * (want ? 1.0f : -1.0f);
            const float m0 = mu.mix;
            for (int c = 0; c < nch && c < 2; ++c)
            {
                auto* x = block.getChannelPointer ((size_t) c);
                float m = m0;
                for (int i = 0; i < n; ++i)
                {
                    m = juce::jlimit (0.0f, 1.0f, m + step);
                    const double in = x[i];
                    double v = in;
                    for (auto& bq : mu.f[(size_t) c]) { const double y = bq.process (v); v = kind == 0 ? v - y : y; }   // twice: a clear hole
                    x[i] = (float) (in + m * (v - in));
                }
                mu.mix = m;
            }
        }
    }
    void applyBandSolo (juce::dsp::AudioBlock<float>& block, int nch, int n)
    {
        const int path = eqSoloPath.load(), band = eqSoloBand.load();
        const bool want = path > 0 && band >= 0 && band < EqSettings::kBands;
        if (! want && soloMix <= 0.0f) return;
        if (want)
        {
            const EqSettings& e = path == 1 ? params.dry.eq : path == 2 ? params.wet.eq : params.preEq;
            const double f = juce::jlimit (20.0, 0.45 * sr, (double) e.freq[band]);
            const double q = juce::jlimit (0.1, 10.0, (double) e.q[band]);   // same range as the band's Q
            Biquad proto;
            const int side = bandSide (e, band);
            if (side == 1)      proto.setLowPass (f, 0.70710678, sr);
            else if (side == 2) proto.setHighPass (f, 0.70710678, sr);
            else                               proto.setBandPass (f, q, sr);
            for (auto& b : soloBp) { b.b0 = proto.b0; b.b1 = proto.b1; b.b2 = proto.b2; b.a1 = proto.a1; b.a2 = proto.a2; }
            if (soloMix <= 0.0f) for (auto& b : soloBp) b.reset();
        }
        const float step = (float) (1.0 / (0.02 * sr)) * (want ? 1.0f : -1.0f);
        float m0 = soloMix;
        for (int c = 0; c < nch && c < 2; ++c)
        {
            auto* x = block.getChannelPointer ((size_t) c);
            float m = m0;
            for (int i = 0; i < n; ++i)
            {
                m = juce::jlimit (0.0f, 1.0f, m + step);
                const double v = x[i];
                x[i] = (float) (v + m * (soloBp[(size_t) c].process (v) - v));
            }
            soloMix = m;
        }
    }

public:
    // UI: Delta on/off. For listening only, like solo: not saved, and off when the window closes.
    void setDelta (bool on) { deltaOn.store (on); }
    bool getDelta() const { return deltaOn.load(); }
    // UI: solo an EQ band (path 1 = Dry EQ, 2 = Wet EQ, 3 = pre EQ; band 0..7), or -1 = off
    // EQ band mutes: takes those bands' parts of the spectrum out of the output, the opposite of solo.
    // For listening only, like solo (not saved, and off when the window closes). bit b = band b.
    void setEqMutes (int path, int mask) { eqMutes.store (path > 0 ? path * 256 + (mask & 255) : 0); }
    void setEqSolo (int path, int band) { eqSoloBand = band; eqSoloPath = band < 0 ? 0 : path; }
private:

    struct Channel
    {
        Biquad hp1, hp2, bump, dip, dc;    // fixed (measured) EQ
        Biquad inter; // interstage coupling cap, runs at the oversampled rate
        Biquad inter2; // the same cap for the other drive types (so a crossfade can run both)
        DriveTypes::State ts;   // the other drive types' memory
        std::array<Biquad, DryPhase::numSecondOrder> dryPhase;   // dry-path phase match
        Biquad kHp1, kHp2, kBump, kDip, kInter, kDc;               // Keep lows: the tube path's fixed voicing
        void resetKeep() { for (auto* b : { &kHp1, &kHp2, &kBump, &kDip, &kInter, &kDc }) b->reset(); }
    };

    double sr = 48000;
    int channels = 2;
    std::vector<Channel> ch;
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
    std::unique_ptr<juce::dsp::Oversampling<float>> dryOversampler;
    juce::AudioBuffer<float> dryBuf, scBuf, scRing;   // scRing: the sidechain's delay line
    int scPos = 0;
    juce::AudioBuffer<float> refBuf, refRing;   // Delta's reference, and its delay to line up with the strips
    std::atomic<bool> deltaOn { false };
    float deltaMix = 0.0f, refGain = 1.0f;
    int refPos = 0, refWarm = 0;
    bool refStale = true;
    std::atomic<bool> scPresent { false };
    ChannelStrip dryStrip, wetStrip;

public:
    // meters for the UI (call from the message thread)
    float dryGainReductionDb() const { return dryStrip.getGainReductionDb(); }
    float wetGainReductionDb() const { return wetStrip.getGainReductionDb(); }
    bool hasSidechain() const { return scPresent.load(); }
    SpectrumTap tapSc, tapPreIn, tapPreOut;   // sidechain; before the HPF + pre-sat EQ, and after them
    ChannelStrip& strip (bool wet) { return wet ? wetStrip : dryStrip; }
    float dryMakeupDb() const { return dryStrip.getMakeupDb(); }
    float wetMakeupDb() const { return wetStrip.getMakeupDb(); }
    // input (after the Input trim) and output peaks, per channel, since the last call
    float takeInPeak (int c) { return inPeak[(size_t) (c & 1)].exchange (0.0f); }
    float takeOutPeak (int c) { return outPeak[(size_t) (c & 1)].exchange (0.0f); }
private:
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smPre { 1.0f }, smPost { 1.0f }, smOut { 1.0f }, smIn { 1.0f };
    juce::SmoothedValue<float> smMixW { 1.0f }, smMixD { 0.0f };   // Mix crossfade gains
    std::array<std::atomic<float>, 2> inPeak {}, outPeak {};     // meters (UI takes them)
    float fastAuto = 0.0f;        // seconds left of quick Auto Gain re-matching
    std::atomic<bool> autoRematch { false };
public:
    void requestAutoRematch() { autoRematch.store (true); }   // UI: a level-changing knob is being turned
private:
    juce::SmoothedValue<float> smDrive, smDensity, smEven, smOdd;
    bool firstBlock = true;
    // drive type: the active core, and the one fading out after a switch
    int curType = DriveTypes::tube, oldType = DriveTypes::tube;
    float memNow = 0.0f;             // magnetic memory amount (glides when switched)
    bool memSnap = true;
    float lowsMatch = 1.0f, ironClean = 1.0f;   // IRON + Keep Lows: how much of the level fix is in, and the gain it makes
    bool lowsSnap = true;
    float typeFade = 0.0f;           // 1 -> 0: weight of the outgoing core
    float oldG = 1.0f, oldP = 1.0f;  // outgoing core's drive gain and output gain
    KneeTable diodeKnee;             // DIODE curve (rebuilt only when Density moves)
    bool postComp = false;           // after a switch: output gain still gliding to the new type's
    // user HPF, one per slope: plan, wet-path filter, dry-path all-pass, and the pair Keep lows uses
    struct Hpf
    {
        Coherent::Stage stage;
        Coherent::Main main, keepMain;
        Coherent::Allpass ap, keepAp;
        void reset() { main.reset(); keepMain.reset(); ap.reset(); keepAp.reset(); stage.snapNext(); }
    };
    std::array<Hpf, 5> hpf;   // [0] 24, [1] 12, [2] 6 dB/oct; [3] + [4] in series = 36 dB/oct
    juce::AudioBuffer<float> keepBuf, keepBuf2;   // Keep lows: the clean lows under the HPF (+ scratch)
    float keepMix = 0.0f;
    bool keepStale = true;
    float oddMakeup = 1.0f, oddPowAvg = 0.0f, refPowAvg = 0.0f;
    Params params;
    KneeTable knee1, knee2;   // input stage (fixed), output stage (follows Drive)
    std::vector<KneeTable> kneeCache;   // output-stage curve for Drive 0..100, used while the follower moves Drive
    FourBandEQ preEqF, postEqF;         // expanded pre EQ (wet path), and its Link mirror after the tubes
    static constexpr int kEnvChunk = 64;
    juce::int64 sampleCount = 0;
    float envLin = 0.0f, envAvgDb = -100.0f, envOffset = 0.0f;
    juce::SmoothedValue<float> smEnvAmt;
    std::atomic<float> modDrive { 25.0f };
    bool dryStale = true;     // dry filters skipped while the Mix is at 100 %
    std::array<std::array<Biquad, 2>, 2> kIn, kOut;   // K-weighting for auto gain (in / out, per channel)
    float inShort = 0.0f, outShort = 0.0f, inBlock = 0.0f, inLong = 0.0f, outLong = 0.0f;
    float autoGainDb = 0.0f, autoApplied = 0.0f;
    std::atomic<float> autoMeter { 0.0f };
    std::atomic<float> drivenMeter { 0.0f };
    std::atomic<int> eqSoloPath { 0 }, eqSoloBand { -1 }, eqMutes { 0 };
    struct BandMute { std::array<std::array<Biquad, 2>, 2> f; float mix = 0.0f; };
    std::array<BandMute, EqSettings::kBands> mutes;
    int mutePath = 2;
    std::array<Biquad, 2> soloBp;
    float soloMix = 0.0f;
public:
    int testSolo = 0;         // offline measurement only: 1 = output wet path only, 2 = dry only
};
