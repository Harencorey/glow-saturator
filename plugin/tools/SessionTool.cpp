// GlowSession: runs the whole plug-in (parameters, session loading, DSP) offline, to compare versions.
//   GlowSession params                                  every parameter: version hint, ID
//   GlowSession save  out.xml [id=value ...]            a session with these settings (real units)
//   GlowSession xml   in.xml out.xml [reloads]          load a session, save it again (that many times)
//   GlowSession run   in.xml in.wav out.wav [block=512] [rate2=0] [sc=key.wav]
//        block=0: irregular sizes, 1..2048.  rate2: prepared and run at that rate first
// It only uses what every version since v0.1.27 has, so it also builds against older sources.
#include "PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>

static void load (GlowProcessor& p, const juce::String& path)
{
    auto xml = juce::XmlDocument::parse (juce::File::getCurrentWorkingDirectory().getChildFile (path));
    if (xml == nullptr) { std::printf ("cannot read %s\n", path.toRawUTF8()); std::exit (1); }
    juce::MemoryBlock mb; juce::AudioProcessor::copyXmlToBinary (*xml, mb);
    p.setStateInformation (mb.getData(), (int) mb.getSize());
}
static void save (GlowProcessor& p, const juce::String& path)
{
    juce::MemoryBlock mb; p.getStateInformation (mb);
    struct Get : juce::AudioProcessor { using juce::AudioProcessor::getXmlFromBinary; };
    Get::getXmlFromBinary (mb.getData(), (int) mb.getSize())->writeTo (juce::File::getCurrentWorkingDirectory().getChildFile (path));
}
static juce::AudioBuffer<float> readWav (const juce::String& path, double& rate)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (juce::File::getCurrentWorkingDirectory().getChildFile (path)));
    if (r == nullptr) { std::printf ("cannot read %s\n", path.toRawUTF8()); std::exit (1); }
    juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&b, 0, b.getNumSamples(), 0, true, true); rate = r->sampleRate; return b;
}
static void process (GlowProcessor& p, juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& key, int block)
{
    juce::MidiBuffer m; juce::Random rnd (3); const int ch = a.getNumChannels(), n = a.getNumSamples(), sc = p.getTotalNumInputChannels() - ch;
    for (int s = 0; s < n;)
    {
        const int len = juce::jmin (n - s, block > 0 ? block : 1 + rnd.nextInt (2048));
        juce::AudioBuffer<float> b (ch + sc, len); b.clear();
        for (int c = 0; c < ch; ++c) b.copyFrom (c, 0, a, c, s, len);
        for (int c = 0; c < sc; ++c) b.copyFrom (ch + c, 0, key, juce::jmin (c, key.getNumChannels() - 1), s, juce::jlimit (0, len, key.getNumSamples() - s));
        p.processBlock (b, m);
        for (int c = 0; c < ch; ++c) a.copyFrom (c, s, b, c, 0, len);
        s += len;
    }
}
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::StringArray a (argv + 1, argc - 1);
    GlowProcessor p;
    if (a[0] == "params")
        for (auto* q : p.getParameters()) std::printf ("%d %s\n", q->getVersionHint(), dynamic_cast<juce::RangedAudioParameter*> (q)->getParameterID().toRawUTF8());
    else if (a[0] == "save")
    {
        for (int i = 2; i < a.size(); ++i)
        {
            auto* q = p.apvts.getParameter (a[i].upToFirstOccurrenceOf ("=", false, false));
            if (q == nullptr) { std::printf ("no parameter %s\n", a[i].toRawUTF8()); return 1; }
            q->setValueNotifyingHost (q->convertTo0to1 (a[i].fromFirstOccurrenceOf ("=", false, false).getFloatValue()));
        }
        save (p, a[1]);
    }
    else if (a[0] == "xml")
    {
        load (p, a[1]); save (p, a[2]);
        for (int i = 1; i < a[3].getIntValue(); ++i) { GlowProcessor q; load (q, a[2]); save (q, a[2]); }
    }
    else if (a[0] == "run")
    {
        auto opt = [&a] (const char* k, const char* def) { for (auto& s : a) if (s.startsWith (juce::String (k) + "=")) return s.fromFirstOccurrenceOf ("=", false, false); return juce::String (def); };
        double rate = 0, r2 = 0; auto x = readWav (a[2], rate); juce::AudioBuffer<float> key;
        const int block = opt ("block", "512").getIntValue(), maxBlock = block > 0 ? block : 2048;
        load (p, a[1]);
        const auto set = x.getNumChannels() == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        auto l = p.getBusesLayout(); l.inputBuses.getReference (0) = set; l.outputBuses.getReference (0) = set;
        if (opt ("sc", "").isNotEmpty()) { key = readWav (opt ("sc", ""), r2); l.inputBuses.getReference (1) = key.getNumChannels() == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo(); }
        if (! p.setBusesLayout (l)) { std::printf ("layout refused\n"); return 1; }
        if (const double first = opt ("rate2", "0").getDoubleValue(); first > 0)
        {
            p.setRateAndBufferSizeDetails (first, maxBlock); p.prepareToPlay (first, maxBlock);
            auto warm = x; process (p, warm, key, block);
        }
        p.setRateAndBufferSizeDetails (rate, maxBlock); p.prepareToPlay (rate, maxBlock);
        process (p, x, key, block);
        auto f = juce::File::getCurrentWorkingDirectory().getChildFile (a[3]); f.deleteFile();
        juce::WavAudioFormat wav; std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), rate, (unsigned) x.getNumChannels(), 32, {}, 0));
        os.release(); w->writeFromAudioSampleBuffer (x, 0, x.getNumSamples());
    }
    else { std::printf ("see the top of SessionTool.cpp\n"); return 1; }
    return 0;
}
