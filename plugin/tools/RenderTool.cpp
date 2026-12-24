// GlowRender in.wav out.wav [name=value ...]
//   names: drive even odd density hpf preHz preDb postHz postDb out block
//   strips (prefix dry/wet): Level Eq F1-4 G1-4 Q1-4 LS HS Comp In Atk Rel Ratio Out Colour Hpf Mix Mute Solo Order(1=comp first)
//          e.g. wetEq=1 wetG2=4 wetComp=1 wetIn=12 wetRatio=7 dryLevel=-6
//   e.g.   GlowRender in.wav out.wav drive=60 even=80 hpf=120 postDb=-3
//   automation: at=<seconds> applies the settings after it at that time (block-accurate)
//          e.g. wetEq=1 wetG2=6 at=1.5 wetEq=0 at=3 wetEq=1
//   solo=1 / solo=2: output only the wet / dry path (both still processed) - for measurements
// Runs the plugin's DSP offline, in host-sized blocks, and writes a 32-bit float WAV.
// The output is latency-compensated so it lines up sample-for-sample with the input.
#include <juce_audio_formats/juce_audio_formats.h>
#include "GlowDSP.h"

static int mutePath = 2, muteMask = 0;   // EQ band mutes
static bool delta = false;               // delta=1: the output minus the clean input

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::printf ("usage: GlowRender in.wav out.wav [drive= even= odd= density= hpf= preHz= preDb= postHz= postDb= mix= out= block=]\n");
        return 1;
    }
    juce::File in (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
    juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));

    GlowDSP::Params p;
    int block = 512, solo = 0, bsPath = 0, bsBand = -1;
    juce::String scPath;
    bool explicitMix = false, rematch = false;   // rematch=1: as if the knob was turned in the UI (fast Auto Gain re-match)
    float legacyDryDb = -60.0f, legacyWetDb = 0.0f;   // old dryLevel / wetLevel keys
    // settings before the first at= apply from the start; each at=<seconds> starts a new
    // automation point whose settings are applied on top of the previous ones at that time
    std::vector<std::pair<double, std::vector<juce::String>>> points { { 0.0, {} } };
    for (int a = 3; a < argc; ++a)
    {
        const juce::String arg (argv[a]);
        if (arg.startsWith ("at=")) points.push_back ({ arg.substring (3).getDoubleValue(), {} });
        else if (arg.startsWith ("sc=")) scPath = arg.substring (3);   // sidechain WAV (same rate)
        else points.back().second.push_back (arg);
    }
    auto apply = [&p, &block, &solo, &bsPath, &bsBand, &explicitMix, &legacyDryDb, &legacyWetDb, &rematch] (const juce::String& arg) -> bool
    {
        const auto key = arg.upToFirstOccurrenceOf ("=", false, false);
        const float v = arg.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
        if      (key == "drive")   p.drive = v;
        else if (key == "even")    p.even = v;
        else if (key == "odd")     p.odd = v;
        else if (key == "density") p.density = v;
        else if (key == "hpf")     p.hpfHz = v;
        else if (key == "hpf24")   p.hpfSlope = v > 0.5f ? 2 : 1;   // legacy key
        else if (key == "type")    p.type = (int) v;                // 0 tube, 1 iron, 2 tape, 3 diode
        else if (key == "mem")     p.magMemory = v > 0.5f;           // IRON / TAPE magnetic memory
        else if (key == "slope")   p.hpfSlope = (int) v;            // 0 = 6, 1 = 12, 2 = 24, 3 = 36 dB/oct
        else if (key == "keep")    p.keepLows = v > 0.5f;
        else if (key == "ironMatch") p.ironLowsMatch = v > 0.5f;   // 0 = IRON + Keep Lows as up to v0.1.33
        else if (key == "dryLevel") legacyDryDb = v;   // old keys: the Dry/Wet balance -> Mix (+ Output)
        else if (key == "wetLevel") legacyWetDb = v;
        else if (key.startsWith ("dry") || key.startsWith ("wet"))   // each path's EQ / comp
        {
            auto& st = key.startsWith ("dry") ? p.dry : p.wet;
            const auto k = key.substring (3);
            const int b = k.getLastCharacter() - '1', nb = EqSettings::kBands;
            const auto k2 = k.dropLastCharacters (1);
            if (k2 == "DR" && b >= 0 && b < nb)      { st.eq.dynRange[b] = v; return true; }    // dynamic EQ: range, threshold, attack, release, ext key
            if (k2 == "DT" && b >= 0 && b < nb)      { st.eq.dynThresh[b] = v; return true; }
            if (k2 == "DA" && b >= 0 && b < nb)      { st.eq.dynAttack[b] = v; return true; }
            if (k2 == "DL" && b >= 0 && b < nb)      { st.eq.dynRelease[b] = v; return true; }
            if (k2 == "DX" && b >= 0 && b < nb)      { st.eq.dynExt[b] = v > 0.5f; return true; }
            if (k2 == "DS" && b >= 0 && b < nb)      { st.eq.dynSpectral[b] = v > 0.5f; return true; }   // spectral on, sensitivity
            if (k2 == "DN" && b >= 0 && b < nb)      { st.eq.dynSens[b] = v; return true; }
            if (k2 == "T" && b >= 0 && b < nb)       { st.eq.type[b] = (int) v; return true; }   // BandType
            if (k == "Ext")                          { st.comp.extKey = v > 0.5f; return true; }
            if      (k == "Level")  st.levelDb = v;
            else if (k == "Eq")     st.eq.on = v > 0.5f;
            else if (k.length() == 2 && k[0] == 'F' && b >= 0 && b < nb) st.eq.freq[b] = v;
            else if (k.length() == 2 && k[0] == 'G' && b >= 0 && b < nb) st.eq.gain[b] = v;
            else if (k.length() == 2 && k[0] == 'Q' && b >= 0 && b < nb) st.eq.q[b] = v;
            else if (k.length() == 2 && k[0] == 'B' && b >= 0 && b < nb) st.eq.bandOn[b] = v > 0.5f;   // band in/out
            else if (k == "LS")     st.eq.lowShelf = v > 0.5f;
            else if (k == "HS")     st.eq.highShelf = v > 0.5f;
            else if (k == "Comp")   st.comp.on = v > 0.5f;
            else if (k == "In")     st.comp.inputDb = v;
            else if (k == "Atk")    st.comp.attackMs = v;
            else if (k == "Rel")    st.comp.releaseMs = v;
            else if (k == "Ratio")  st.comp.ratio = (int) v;
            else if (k == "Out")    st.comp.outputDb = v;
            else if (k == "Colour") st.comp.colour = (int) v;
            else if (k == "Hpf")    st.comp.detectorHpf = v > 0.5f;
            else if (k == "Mix")    st.comp.mix = v;
            else if (k == "Auto")   st.comp.autoMakeup = v > 0.5f;
            else if (k == "EqV")    st.eq.voice = (int) v;       // 0 classic, 1 open, 2 punch, 3 passive
            else if (k == "CompV")  st.comp.voice = (int) v;     // 0 classic, 1 stress
            else if (k == "Emph")   st.comp.detectorEmph = v > 0.5f;
            else if (k == "Order")  st.compFirst = v > 0.5f;   // 1 = Comp -> EQ
            else return false;
        }
        else if (key == "out")     p.outputDb = v;
        else if (key == "auto")    p.autoGain = v > 0.5f;
        else if (key == "env")     p.envAmount = v;
        else if (key == "envSpeed") p.envSpeed = v;
        else if (key == "peq")     p.preEq.on = v > 0.5f;
        else if (key == "peqLink") p.preEqLink = v > 0.5f;
        else if (key == "peqLF")   p.preEq.freq[0] = v;
        else if (key == "peqLG")   p.preEq.gain[0] = v;
        else if (key == "peqMF")   p.preEq.freq[1] = v;
        else if (key == "peqMG")   p.preEq.gain[1] = v;
        else if (key == "peqMQ")   p.preEq.q[1] = v;
        else if (key == "peqLQ")   p.preEq.q[0] = v;
        else if (key == "peqHQ")   p.preEq.q[3] = v;
        else if (key == "peqHF")   p.preEq.freq[3] = v;
        else if (key == "peqHG")   p.preEq.gain[3] = v;
        else if (key.length() == 5 && key.startsWith ("pre") && key[4] >= '1' && key[4] <= '8')   // any pre-sat band: preF5= preG5= preQ5= preB5=
        {
            const int b = key[4] - '1';
            if      (key[3] == 'F') p.preEq.freq[b] = v;
            else if (key[3] == 'G') p.preEq.gain[b] = v;
            else if (key[3] == 'Q') p.preEq.q[b] = v;
            else if (key[3] == 'B') p.preEq.bandOn[b] = v > 0.5f;
            else return false;
        }
        else if (key == "delta")   delta = v > 0.5f;
        else if (key == "xmix")    { p.mix = v; explicitMix = true; }   // new Mix knob (0..100 %)
        else if (key == "inDb")    p.inputDb = v;
        else if (key == "rematch") rematch = v > 0.5f;
        else if (key == "block")   block = juce::jmax (1, (int) v);
        else if (key == "solo")    solo = (int) v;   // 1 = wet path only, 2 = dry path only (both still run)
        else if (key == "muPath")  mutePath = (int) v;  // EQ band mutes: path 1 dry, 2 wet, and which bands (bit mask)
        else if (key == "muMask")  muteMask = (int) v;
        else if (key == "bsPath")  bsPath = (int) v; // EQ band solo: path 1 dry, 2 wet, 3 pre ...
        else if (key == "bsBand")  bsBand = (int) v; // ... band 0..3 (-1 = off)
        else return false;
        return true;
    };
    for (auto& pt : points)
        for (auto& arg : pt.second)
            if (! apply (arg)) { std::printf ("unknown option %s\n", arg.toRawUTF8()); return 1; }
    p = GlowDSP::Params {};
    for (auto& arg : points.front().second) apply (arg);
    // without xmix=, dryLevel/wetLevel keep their old meaning (independent faders, summed):
    // the same blend as a Mix position plus an overall gain (on Output)
    auto withMix = [&explicitMix, &legacyDryDb, &legacyWetDb] (GlowDSP::Params q)
    {
        if (! explicitMix)
        {
            auto lin = [] (float db) { return db <= -60.0f ? 0.0f : juce::Decibels::decibelsToGain (db); };
            float g = 0.0f;
            GlowDSP::legacyMix (lin (legacyDryDb), lin (legacyWetDb), q.mix, g);
            if (! q.autoGain) q.outputDb += g;
        }
        return q;
    };

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (in));
    if (! reader) { std::printf ("cannot read %s\n", argv[1]); return 1; }

    const int nch = (int) reader->numChannels;
    const int len = (int) reader->lengthInSamples;
    GlowDSP dsp;
    dsp.prepare (reader->sampleRate, block, nch);
    dsp.setParams (withMix (p));
    dsp.testSolo = solo;
    dsp.setEqSolo (bsPath, bsBand);
    dsp.setDelta (delta);
    if (muteMask > 0) dsp.setEqMutes (mutePath, muteMask);
    const int lat = dsp.getLatencySamples();

    juce::AudioBuffer<float> buf (nch, len + lat + block);
    buf.clear();
    reader->read (&buf, 0, len, 0, true, true);

    juce::AudioBuffer<float> scb;
    if (scPath.isNotEmpty())
    {
        std::unique_ptr<juce::AudioFormatReader> sr (fm.createReaderFor (juce::File::getCurrentWorkingDirectory().getChildFile (scPath)));
        if (! sr) { std::printf ("cannot read the sidechain file\n"); return 1; }
        scb.setSize ((int) sr->numChannels, buf.getNumSamples()); scb.clear();
        sr->read (&scb, 0, juce::jmin ((int) sr->lengthInSamples, scb.getNumSamples()), 0, true, true);
    }

    const double t0 = juce::Time::getMillisecondCounterHiRes();
    size_t nextPoint = 1;
    double drivenSum = 0.0; float drivenMax = 0.0f; int drivenN = 0;
    for (int start = 0; start < buf.getNumSamples(); start += block)
    {
        while (nextPoint < points.size() && start >= (int) (points[nextPoint].first * reader->sampleRate))
        {
            for (auto& arg : points[nextPoint].second) apply (arg);
            dsp.setParams (withMix (p));
            dsp.setEqSolo (bsPath, bsBand);
            dsp.setDelta (delta);
            if (rematch) { dsp.requestAutoRematch(); rematch = false; }
            ++nextPoint;
        }
        const int n = juce::jmin (block, buf.getNumSamples() - start);
        juce::dsp::AudioBlock<float> b (buf);
        auto sub = b.getSubBlock ((size_t) start, (size_t) n);
        if (scPath.isNotEmpty()) { const auto k = juce::dsp::AudioBlock<float> (scb).getSubBlock ((size_t) start, (size_t) n); dsp.process (sub, &k); }
        else dsp.process (sub);
        if (const float d = dsp.takeDrivenness(); d > 0.0f) { drivenSum += d; drivenMax = juce::jmax (drivenMax, d); ++drivenN; }
    }
    if (drivenN > 0)
        std::printf ("driven: mean %.1f dB, max %.1f dB (distortion re. signal)\n",
                     10.0 * std::log10 (drivenSum / drivenN + 1e-30), 10.0 * std::log10 (drivenMax + 1e-30));

    const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
    const double audioMs = 1000.0 * buf.getNumSamples() / reader->sampleRate;
    std::printf ("dsp time %.1f ms for %.1f s of audio = %.2f %% of one core\n", ms, audioMs / 1000.0, 100.0 * ms / audioMs);

    juce::AudioBuffer<float> res (nch, len);
    for (int c = 0; c < nch; ++c) res.copyFrom (c, 0, buf, c, lat, len);

    out.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (out.createOutputStream());
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), reader->sampleRate, (unsigned) nch, 32, {}, 0));
    if (! w) { std::printf ("cannot write\n"); return 1; }
    os.release();
    w->writeFromAudioSampleBuffer (res, 0, len);
    std::printf ("rendered %d samples, latency %d\n", len, lat);
    return 0;
}
