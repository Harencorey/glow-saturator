// Drives the real GlowProcessor (as a host would) to check timing: an impulse must come out
// at the reported latency both when processing and when bypassed, including across a toggle.
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParamsV0133.h"

static int impulsePosition (const juce::AudioBuffer<float>& b, int ch)
{
    int best = -1; float mx = 0.0f;
    for (int i = 0; i < b.getNumSamples(); ++i)
        if (std::abs (b.getSample (ch, i)) > mx) { mx = std::abs (b.getSample (ch, i)); best = i; }
    return best;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    bool ok = true;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        GlowProcessor p;
        const int block = 256;
        p.setPlayConfigDetails (2, 2, sr, block);
        p.prepareToPlay (sr, block);
        const int lat = p.getLatencySamples();

        auto run = [&] (bool bypassed, int impulseAt)
        {
            juce::AudioBuffer<float> all (2, block * 8);
            all.clear();
            all.setSample (0, impulseAt, 0.5f); all.setSample (1, impulseAt, 0.5f);
            juce::MidiBuffer m;
            for (int s = 0; s < all.getNumSamples(); s += block)
            {
                juce::AudioBuffer<float> b (all.getArrayOfWritePointers(), 2, s, block);
                if (bypassed) p.processBlockBypassed (b, m); else p.processBlock (b, m);
            }
            return impulsePosition (all, 0) - impulseAt;
        };
        // warm up both paths, then measure: processing, bypassed, processing again
        run (false, 100); run (true, 100);
        const int dProc = run (false, 300), dByp = run (true, 300), dProc2 = run (false, 300);
        const bool good = dProc == lat && dByp == lat && dProc2 == lat;
        ok &= good;
        std::printf ("%6.0f Hz: reported latency %d | impulse delay processing %d, bypassed %d, processing again %d  %s\n",
                     sr, lat, dProc, dByp, dProc2, good ? "OK" : "MISMATCH");

        // stereo: identical L/R in -> identical L/R out through the full processor
        juce::AudioBuffer<float> b (2, block);
        juce::Random r (7);
        for (int i = 0; i < block; ++i) { const float v = r.nextFloat() - 0.5f; b.setSample (0, i, v); b.setSample (1, i, v); }
        juce::MidiBuffer m;
        p.processBlock (b, m);
        float diff = 0.0f;
        for (int i = 0; i < block; ++i) diff = juce::jmax (diff, std::abs (b.getSample (0, i) - b.getSample (1, i)));
        std::printf ("          L/R identical through processor: max |L-R| = %g  %s\n", diff, diff <= 0.0f ? "OK" : "MISMATCH");
        ok &= diff <= 0.0f;
        p.releaseResources();
    }
    {   // external sidechain: a kick on the sidechain ducks a steady tone; with nothing routed, nothing happens
        auto run = [] (bool connect, bool kick, int block)
        {
            GlowProcessor p;
            if (connect) p.enableAllBuses();
            p.setRateAndBufferSizeDetails (48000.0, block);
            p.prepareToPlay (48000.0, block);
            auto set = [&p] (const char* id, float v) { auto* rp = p.apvts.getParameter (id); rp->setValueNotifyingHost (rp->convertTo0to1 (v)); };
            set ("autoGain", 0); set ("wetCompOn", 1); set ("wetCompExt", 1); set ("wetCompInput", 6);
            juce::AudioBuffer<float> b (p.getTotalNumInputChannels(), block); juce::MidiBuffer m; double ph = 0.0; float last = 0.0f;
            for (int k = 0; k < 48000 / block; ++k)
            {
                for (int i = 0; i < block; ++i, ph += 200.0 / 48000.0)
                {
                    const float v = 0.1f * (float) std::sin (juce::MathConstants<double>::twoPi * ph);
                    b.setSample (0, i, v); b.setSample (1, i, v);
                    if (connect) for (int c = 2; c < 4; ++c) b.setSample (c, i, kick ? 8.0f * v : 0.0f);
                }
                p.processBlock (b, m); last = b.getRMSLevel (0, 0, block);
            }
            return juce::Decibels::gainToDecibels (last);
        };
        const float off = run (false, false, 480), idle = run (true, false, 480), hit = run (true, true, 480);
        const bool good = std::abs (off - idle) < 0.01f && hit < idle - 6.0f;
        std::printf ("sidechain: unrouted %.2f dB, silent key %.2f dB, loud key %.2f dB  %s\n", off, idle, hit, good ? "OK" : "FAIL");
        ok &= good;
    }
    {   // band types: the picker, the older Shelf switches, and delete putting everything back
        GlowProcessor p;
        std::atomic<bool> keepOn { false };
        EqPanel panel (p.apvts, "wet", "WET", EqPanel::Live { &p.strip (true).tapPre, &p.strip (true).tapPost, &p.sidechainTap(), [] { return 48000.0; },
                       [] (int) { return 0.0f; }, [] (int) { return 0.0f; }, [] { return false; }, &keepOn });
        panel.setSize (1100, 440);
        EqCurve c (p.apvts, "wet"); c.clean = true;
        auto shelfSwitch = [&p] (const char* id) { return p.apvts.getRawParameterValue (id)->load() > 0.5f; };
        bool good = c.read().typeOf (0) == BandType::lowShelf && c.read().typeOf (3) == BandType::highShelf;   // as always
        for (int b = 0; b < EqSettings::kBands; ++b)
            for (int t = BandType::count - 1; t >= 0; --t) { panel.select (b); panel.setType (b, t); panel.refresh(); good = good && c.read().typeOf (b) == t; }
        good = good && ! shelfSwitch ("wetEqLowShelf") && ! shelfSwitch ("wetEqHighShelf");
        panel.setType (0, BandType::lowShelf); good = good && shelfSwitch ("wetEqLowShelf") && c.read().type[0] == 0;
        panel.setType (5, BandType::notch); c.removeBand (5); c.removeBand (0);
        good = good && c.read().typeOf (5) == BandType::bell && ! EqCurve::working (c.read(), 5) && c.read().typeOf (0) == BandType::lowShelf;
        std::printf ("EQ band types: all 11 on all 8 bands, old shelf switches in step  %s\n", good ? "OK" : "FAIL");
        ok &= good;
    }
    {   // the EQ window: adding, selecting and removing points
        GlowProcessor p;
        EqCurve c (p.apvts, "wet");
        c.clean = true; c.setSize (1000, 400);
        int picked = -99; c.onSelect = [&picked] (int b) { picked = b; };
        auto count = [&c] { const auto e = c.read(); int n = 0; for (int b = 0; b < EqSettings::kBands; ++b) n += EqCurve::working (e, b); return n; };
        bool good = count() == 0;
        for (int i = 0; i < 8; ++i)
        {
            const juce::Point<float> pos (80.0f + 110.0f * (float) i, 120.0f);
            c.addBand (pos);
            good = good && count() == i + 1 && c.pointOf (picked).getDistanceFrom (pos) < 1.5f;   // lands where it was clicked
            for (int k = 0; k < 40; ++k) c.refresh();   // (now the dB scale may zoom)
        }
        picked = -99; c.addBand ({ 500.0f, 300.0f });
        good = good && picked == -99 && count() == 8;   // full: nothing happens
        for (int b = 0; b < 8; ++b) c.removeBand (b);
        good = good && count() == 0 && picked == -1;
        {   // a real double-click (two presses) on empty graph, then on a resting hint dot: both add a point there
            auto dbl = [&c] (juce::Point<float> pos)
            {
                const auto now = juce::Time::getCurrentTime();
                for (int clicks = 1; clicks <= 2; ++clicks)
                {
                    const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                               &c, &c, now, pos, now, clicks, false);
                    c.mouseDown (ev);
                    if (clicks == 2) c.mouseDoubleClick (ev);
                    c.mouseUp (ev);
                }
            };
            dbl ({ 610.0f, 330.0f });
            good = good && count() == 1 && c.pointOf (picked).getDistanceFrom ({ 610.0f, 330.0f }) < 1.5f;
            const auto hint = c.pointOf (3);
            dbl (hint);
            const auto e = c.read();
            good = good && e.bandOn[3];   // (it used to switch the resting band off instead)
        }
        std::printf ("EQ window: 8 points added where clicked, a 9th ignored, all removed  %s\n", good ? "OK" : "FAIL");
        ok &= good;
    }
    {   // the pre-sat EQ: M and H stay, six more bells by double-clicking, in the small curve and in the big editor
        auto check = [&ok] (bool c, const char* what) { std::printf ("  %-62s %s\n", what, c ? "OK" : "FAIL"); ok &= c; };
        std::printf ("pre-sat EQ:\n");
        for (bool big : { false, true })
        {
            GlowProcessor p; EqCurve c (p.apvts, "pre"); c.clean = big; c.setSize (big ? 1000 : 336, big ? 400 : 78);
            auto count = [&c] { const auto e = c.read(); int n = 0; for (int b = 0; b < EqSettings::kBands; ++b) n += c.present (e, b); return n; };
            auto dbl = [&c] (juce::Point<float> pos, bool right = false)
            {
                const auto now = juce::Time::getCurrentTime();
                for (int clicks = 1; clicks <= (right ? 1 : 2); ++clicks)
                {
                    const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(), pos, right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier,
                                               0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, pos, now, clicks, false);
                    c.mouseDown (ev); if (clicks == 2) c.mouseDoubleClick (ev); c.mouseUp (ev);
                }
                for (int k = 0; k < 40; ++k) c.refresh();
            };
            int picked = -1; c.onSelect = [&picked] (int b) { picked = b; };
            c.refresh();
            bool good = count() == 2;
            const float w = (float) c.getWidth(), h = (float) c.getHeight();
            for (int i = 0; i < 6; ++i)
            {
                const juce::Point<float> pos (w * (0.08f + 0.15f * (float) i), h * 0.25f);
                picked = -1; c.addBand (pos);
                good = good && count() == 3 + i && picked >= 0 && picked != 1 && picked != 3 && c.pointOf (picked).getDistanceFrom (pos) < 1.5f;
                for (int k = 0; k < 40; ++k) c.refresh();
            }
            c.addBand ({ w * 0.5f, h * 0.8f }); good = good && count() == 8 && c.read().on;
            check (good, big ? "big editor: 6 bands added where clicked, a 7th ignored" : "small curve: 6 bands added where clicked, a 7th ignored");
            for (int b : { 0, 2, 4, 5, 6, 7 }) dbl (c.pointOf (b), true);
            const auto e = c.read();
            good = count() == 2 && ! e.bandOn[0] && ! e.bandOn[2] && e.bandOn[1] && e.bandOn[3];
            dbl ({ w * 0.3f, h * 0.8f }); good = good && count() == 3;                        // a real double-click
            dbl (c.pointOf (1)); good = good && ! c.read().bandOn[1] && count() == 3;         // on M: bypass, as before
            check (good, "  right-click deletes, double-click adds, M still bypasses");
        }
        GlowProcessor p; std::atomic<bool> on { true };
        EqPanel panel (p.apvts, "pre", "PRE-SAT", EqPanel::Live { &p.preEqTap (false), &p.preEqTap (true), nullptr, [] { return 48000.0; }, {}, {}, [] { return false; }, &on });
        panel.setSize (1100, 440);
        int solo = -2, mute = -1; panel.setSoloHandler ([&solo] (int b) { solo = b; }); panel.setMuteHandler ([&mute] (int m) { mute = m; });
        auto click = [&panel] (const juce::String& text)
        {
            std::function<bool (juce::Component&)> find = [&] (juce::Component& c)
            {
                if (auto* b = dynamic_cast<juce::TextButton*> (&c); b != nullptr && b->getButtonText() == text && b->onClick) { b->onClick(); return true; }
                for (auto* k : c.getChildren()) if (find (*k)) return true;
                return false;
            };
            return find (panel);
        };
        for (int b = 0; b < EqSettings::kBands; ++b) { panel.pick (b); panel.refresh(); }
        panel.pick (1); bool good = click ("S") && solo == 1 && click ("M") && mute == 2;
        solo = -2; panel.relisten(); good = good && solo == 1;
        good = good && click ("S") && solo == -1;
        check (good, "big editor: every band picks, Solo latches and lets go, Mute works");
        {   // the window as a whole: the feed goes back to the small curve, Delta ends with the window
            GlowProcessor q; q.setPlayConfigDetails (2, 2, 48000.0, 512); q.prepareToPlay (48000.0, 512);
            std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor()); auto* glow = dynamic_cast<GlowEditor*> (ed.get());
            auto feeds = [&q] { juce::AudioBuffer<float> b (2, 512); b.clear(); juce::MidiBuffer m; for (bool a : { false, true }) q.preEqTap (a).pull ([] (float) {});
                                q.processBlock (b, m); int n = 0; for (bool a : { false, true }) q.preEqTap (a).pull ([&n] (float) { ++n; }); return n == 1024; };
            bool fed = feeds(); glow->togglePanel ("pre", ModuleIcon::Kind::eq); fed = fed && feeds();
            glow->togglePanel ("pre", ModuleIcon::Kind::eq); fed = fed && feeds(); glow->togglePanel ("wet", ModuleIcon::Kind::eq); fed = fed && feeds();
            q.setDelta (true); ed.reset();
            check (fed && ! feeds() && ! q.getDelta(), "analyzer follows whichever pre EQ view is open; closing ends it and Delta");
            q.showPreAnalyser = false; q.setDelta (true); juce::MemoryBlock mb; q.getStateInformation (mb);
            GlowProcessor r; r.setStateInformation (mb.getData(), (int) mb.getSize());
            check (! r.showPreAnalyser && ! r.getDelta(), "analyzer off is remembered in the session, Delta never is");
        }
    }
    {   // every EQ design the knobs (and dynamics on top) can reach is stable, and close to the analog curve
        int bad = 0, total = 0; double err = 0.0;
        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
            for (auto kind : { Coherent::Kind::peak, Coherent::Kind::lowShelf, Coherent::Kind::highShelf })
                for (double f = 20.0; f <= 20000.0; f *= 1.06)
                    for (double gain : { -36.0, -24.0, -18.0, -12.0, -9.0, -6.0, -3.0, -0.5, 0.0, 0.5, 3.0, 6.0, 9.0, 12.0, 18.0, 24.0, 36.0 })
                        for (double q : { 0.05, 0.1, 0.3, 0.7, 1.0, 2.0, 5.0, 10.0, 30.0 })
                        {
                            const auto c = Coherent::designMatched (kind, f, gain, q, rate);
                            const bool stable = std::isfinite (c.b0 + c.b1 + c.b2 + c.a1 + c.a2) && std::abs (c.a2) < 1.0 && std::abs (c.a1) < 1.0 + c.a2;
                            ++total; bad += ! stable;
                            if (q == 0.7 && std::abs (gain) <= 12.0)   // (magDb counts a filter twice) shelves: the far end lands on the knob's gain
                            {
                                if (kind == Coherent::Kind::highShelf) err = std::max (err, std::abs (Coherent::magDb (c, 0.001, rate)));
                                if (kind == Coherent::Kind::lowShelf)  err = std::max (err, std::abs (0.5 * Coherent::magDb (c, 0.001, rate) - gain));
                            }
                        }
        const bool good = bad == 0 && err < 0.05;
        std::printf ("matched EQ designs: %d of %d unstable, shelf floor error %.3f dB  %s\n", bad, total, err, good ? "OK" : "FAIL");
        ok &= good;
    }
    // ---- presets ----
    {
        auto check = [&ok] (bool c, const char* what) { std::printf ("  %-62s %s\n", what, c ? "OK" : "FAIL"); ok &= c; };
        std::printf ("presets:\n");
        GlowProcessor p;
        auto& pm = p.presets;
        auto val = [&p] (const char* id) { auto* rp = p.apvts.getParameter (id); return rp->convertFrom0to1 (rp->getValue()); };
        auto set = [&p] (const char* id, float v) { auto* rp = p.apvts.getParameter (id); rp->setValueNotifyingHost (rp->convertTo0to1 (v)); };

        // every factory preset only names real parameters, and loading applies its values
        bool allIds = true, applied = true;
        for (auto& f : PresetManager::factory())
        {
            for (auto& [id, v] : f.values)
                if (p.apvts.getParameter (id) == nullptr) { std::printf ("    unknown id %s in %s\n", id, f.name); allIds = false; }
            pm.load (f.name);
            for (auto& [id, v] : f.values)
                if (auto* rp = p.apvts.getParameter (id); rp != nullptr && std::abs (rp->convertFrom0to1 (rp->getValue()) - v) > 0.05f)
                { std::printf ("    %s: %s = %.2f, want %.2f\n", f.name, id, rp->convertFrom0to1 (rp->getValue()), v); applied = false; }
            if (pm.isModified()) applied = false;
        }
        check (allIds, "factory presets only use existing parameter IDs");
        check (applied, "factory presets apply their values and read as unmodified");

        pm.load ("Default");
        check (! pm.isModified() && std::abs (val ("drive") - 25.0f) < 1e-3f, "Default = plugin defaults");

        // user preset round trip
        const juce::String name = "ProcTest Temp Preset";
        set ("drive", 63.0f); set ("wetEqOn", 1.0f); set ("wetEqGain2", -7.5f); set ("hpf", 120.0f); set ("dryCompRatio", 5.0f);
        check (pm.isModified(), "changing a knob marks the preset modified");
        check (pm.save (name) && pm.isUser (name) && pm.getCurrentName() == name && ! pm.isModified(), "save writes a user preset and makes it current");
        pm.load ("Default");
        check (val ("drive") < 25.01f && val ("wetEqGain2") > -0.01f, "loading Default resets everything");
        pm.load (name);
        check (std::abs (val ("drive") - 63.0f) < 0.02f && std::abs (val ("wetEqGain2") + 7.5f) < 0.02f
               && std::abs (val ("hpf") - 120.0f) < 0.2f && std::abs (val ("dryCompRatio") - 5.0f) < 0.01f, "user preset loads back exactly");

        // session save/restore keeps the preset name and its "unmodified" state
        juce::MemoryBlock mb; p.getStateInformation (mb);
        GlowProcessor q; q.setStateInformation (mb.getData(), (int) mb.getSize());
        check (q.presets.getCurrentName() == name && ! q.presets.isModified(), "session recall keeps the preset name, unmodified");

        check (pm.remove (name) && ! pm.isUser (name), "delete removes the user preset");

        // HPF: Off at the bottom, then 20 Hz; an old session's 10 Hz (Off) stays Off
        auto* h = p.apvts.getParameter ("hpf");
        check (std::abs (h->convertFrom0to1 (0.0f) - GlowDSP::kHpfOffHz) < 1e-3f && h->getText (0.0f, 10) == "Off", "HPF bottom of the knob = Off");
        check (std::abs (h->getNormalisableRange().snapToLegalValue (19.7f) - 20.0f) < 1e-3f
               && std::abs (h->getNormalisableRange().snapToLegalValue (19.2f) - GlowDSP::kHpfOffHz) < 1e-3f, "HPF snaps to Off or 20 Hz, nothing in between");
        check (h->getText (h->convertTo0to1 (20.0f), 10) == "20 Hz", "HPF first step reads 20 Hz");
        auto xml = p.apvts.copyState().createXml();
        for (auto* e : xml->getChildWithTagNameIterator ("PARAM")) if (e->getStringAttribute ("id") == "hpf") e->setAttribute ("value", 10.0);
        GlowProcessor r; juce::MemoryBlock mb2; juce::AudioProcessor::copyXmlToBinary (*xml, mb2); r.setStateInformation (mb2.getData(), (int) mb2.getSize());
        check (r.apvts.getParameter ("hpf")->getText (r.apvts.getParameter ("hpf")->getValue(), 10) == "Off", "old session with HPF at 10 Hz loads as Off");

        // a session saved before the Mix knob (v0.1.26): Dry -6 / Wet 0 summed, a Wet comp, no Keep Lows
        //  -> Mix 66.6 % + Output +3.53 dB (the same blend and level), the Wet comp kept, Keep Lows off
        auto oldSession = [] (std::function<void (juce::XmlElement&)> edit)
        {
            GlowProcessor fresh;
            auto old = fresh.apvts.copyState().createXml();
            juce::Array<juce::XmlElement*> drop;
            for (auto* e : old->getChildWithTagNameIterator ("PARAM"))
            {
                const auto id = e->getStringAttribute ("id");
                if (id == "mix" || id == "keepLows" || id == "inputGain") drop.add (e);
                if (id == "autoGain" || id.endsWith ("CompAuto")) e->setAttribute ("value", 0.0);   // off in the old versions
            }
            for (auto* e : drop) old->removeChildElement (e, true);
            edit (*old);
            auto t = std::make_unique<GlowProcessor>();
            t->apvts.getParameter ("output")->setValueNotifyingHost (0.9f);   // must not leak through
            juce::MemoryBlock m3; juce::AudioProcessor::copyXmlToBinary (*old, m3); t->setStateInformation (m3.getData(), (int) m3.getSize());
            return t;
        };
        auto addParam = [] (juce::XmlElement& x, const char* id, double value)
        {
            auto* e = x.createNewChildElement ("PARAM"); e->setAttribute ("id", id); e->setAttribute ("value", value);
        };
        {
            GlowProcessor fresh;
            check (fresh.apvts.getRawParameterValue ("keepLows")->load() > 0.5f
                   && std::abs (fresh.apvts.getRawParameterValue ("mix")->load() - 100.0f) < 1e-3f, "new instance: Keep Lows on, Mix 100 %");
            auto t = oldSession ([&] (juce::XmlElement& x)
            {
                addParam (x, "dryLevel", -6.0); addParam (x, "wetLevel", 0.0);
                for (auto* e : x.getChildWithTagNameIterator ("PARAM"))
                {
                    if (e->getStringAttribute ("id") == "wetCompOn") e->setAttribute ("value", 1.0);
                    if (e->getStringAttribute ("id") == "wetCompInput") e->setAttribute ("value", 9.0);
                }
                for (auto* e : x.getChildWithTagNameIterator ("PARAM")) if (e->getStringAttribute ("id") == "hpf") e->setAttribute ("value", 120.0);
            });
            auto v = [&t] (const char* id) { return t->apvts.getRawParameterValue (id)->load(); };
            const float d = juce::Decibels::decibelsToGain (-6.0f), w = 1.0f;
            const float g = juce::Decibels::decibelsToGain (v ("output"));
            check (std::abs (g * (1.0f - v ("mix") * 0.01f) - d) < 2e-3f && std::abs (g * v ("mix") * 0.01f - w) < 2e-3f,
                   (juce::String ("old session Dry -6 / Wet 0 -> Mix ") + juce::String (v ("mix"), 1) + " %, Output +"
                    + juce::String (v ("output"), 2) + " dB (same blend and level)").toRawUTF8());
            check (v ("keepLows") < 0.5f, "old session without Keep Lows loads with it off");
            check (v ("wetCompOn") > 0.5f && std::abs (v ("wetCompInput") - 9.0f) < 1e-3f && v ("dryEqOn") < 0.5f,
                   "old session: the Wet comp stays on");
            check (std::abs (v ("inputGain")) < 1e-6f, "old session: input 0 dB");
        }
        {   // a session saved by this version comes back exactly: no legacy conversion on reload
            GlowProcessor a;
            auto setp = [&a] (const char* id, float value) { auto* pa = a.apvts.getParameter (id); pa->setValueNotifyingHost (pa->convertTo0to1 (value)); };
            setp ("mix", 50.0f); setp ("output", 3.0f); setp ("keepLows", 0.0f); setp ("inputGain", 5.0f);
            setp ("wetCompOn", 1.0f); setp ("dryEqGain2", -4.0f); setp ("hpf", 150.0f);
            juce::MemoryBlock mbA; a.getStateInformation (mbA);
            GlowProcessor b; b.setStateInformation (mbA.getData(), (int) mbA.getSize());
            bool same = true;
            for (auto* prm : a.getParameters())
                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
                    same = same && std::abs (rp->getValue() - b.apvts.getParameter (rp->getParameterID())->getValue()) < 1.0e-6f;
            check (same, "session saved by this version loads back unchanged");
            bool noOld = true;
            for (auto* prm : a.getParameters())
                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
                {
                    const auto id = rp->getParameterID();
                    noOld = noOld && ! (id == "dryLevel" || id == "wetLevel" || id.endsWith ("Mute") || id.endsWith ("Solo") || id.startsWith ("master"));
                }
            check (noOld, "removed parameters are really gone (no dead automation lanes)");
        }
        {   // a default v0.1.26 session (Dry Off): Mix 100 %, Output unchanged
            auto t = oldSession ([&] (juce::XmlElement& x) { addParam (x, "dryLevel", -60.0); addParam (x, "wetLevel", 0.0); });
            check (std::abs (t->apvts.getRawParameterValue ("mix")->load() - 100.0f) < 1e-3f
                   && std::abs (t->apvts.getRawParameterValue ("output")->load()) < 1e-4f, "old default session: Mix 100 %, Output 0 dB");
        }
        {   // the old 12/24 slope switch "hpfSlope" -> the 4-way slope (6/12/24/36): 12 stays 12, 24 stays 24
            auto withOldSlope = [&] (double oldValue)
            {
                return oldSession ([&] (juce::XmlElement& x)
                {
                    juce::Array<juce::XmlElement*> drop;
                    for (auto* e : x.getChildWithTagNameIterator ("PARAM")) if (e->getStringAttribute ("id") == "hpfSlopeSel") drop.add (e);
                    for (auto* e : drop) x.removeChildElement (e, true);
                    addParam (x, "hpfSlope", oldValue);
                });
            };
            auto t12 = withOldSlope (0.0), t24 = withOldSlope (1.0);
            check (std::lround (t12->apvts.getRawParameterValue ("hpfSlopeSel")->load()) == 1
                   && std::lround (t24->apvts.getRawParameterValue ("hpfSlopeSel")->load()) == 2,
                   "old session HPF slope 12 / 24 dB loads as 12 / 24 dB");
            GlowProcessor fresh;
            check (std::lround (fresh.apvts.getRawParameterValue ("hpfSlopeSel")->load()) == 2, "new instance: HPF slope 24 dB/oct");
            auto* sp = fresh.apvts.getParameter ("hpfSlopeSel");
            check (sp->getText (sp->convertTo0to1 (0.0f), 20) == "6 dB/oct" && sp->getText (sp->convertTo0to1 (3.0f), 20) == "36 dB/oct",
                   "HPF slope offers 6 / 12 / 24 / 36 dB/oct");
            check (std::lround (fresh.apvts.getRawParameterValue ("driveType")->load()) == 0, "new instance: drive type TUBE");
            check (fresh.apvts.getRawParameterValue ("autoGain")->load() > 0.5f && fresh.apvts.getRawParameterValue ("dryCompAuto")->load() > 0.5f
                   && fresh.apvts.getRawParameterValue ("wetCompAuto")->load() > 0.5f, "new instance: Auto Gain + both comps' Auto Makeup on");
            {
                auto tNoAuto = oldSession ([&] (juce::XmlElement& x)
                {
                    juce::Array<juce::XmlElement*> drop;
                    for (auto* e : x.getChildWithTagNameIterator ("PARAM"))
                        if (e->getStringAttribute ("id") == "autoGain" || e->getStringAttribute ("id").endsWith ("CompAuto")) drop.add (e);
                    for (auto* e : drop) x.removeChildElement (e, true);
                });
                check (tNoAuto->apvts.getRawParameterValue ("autoGain")->load() < 0.5f
                       && tNoAuto->apvts.getRawParameterValue ("wetCompAuto")->load() < 0.5f,
                       "old session from before the auto switches keeps them off");
            }
            auto tOld = oldSession ([&] (juce::XmlElement& x)
            {
                juce::Array<juce::XmlElement*> drop;
                for (auto* e : x.getChildWithTagNameIterator ("PARAM")) if (e->getStringAttribute ("id") == "driveType") drop.add (e);
                for (auto* e : drop) x.removeChildElement (e, true);
            });
            check (std::lround (tOld->apvts.getRawParameterValue ("driveType")->load()) == 0, "old session (no drive type) loads as TUBE");
            {   // circuit voices: new instances get the new circuits, anything older loads as the original ones
                auto raw = [] (GlowProcessor& pr, const char* id) { return (int) std::lround (pr.apvts.getRawParameterValue (id)->load()); };
                check (raw (fresh, "wetCompVoice") == 1 && raw (fresh, "dryEqVoice") == 1 && raw (fresh, "magMemory") == 1, "new instance: new circuits on");
                auto t = oldSession ([&] (juce::XmlElement& x)
                {
                    juce::Array<juce::XmlElement*> drop;
                    for (auto* e : x.getChildWithTagNameIterator ("PARAM"))
                        if (e->getStringAttribute ("id").endsWith ("Voice") || e->getStringAttribute ("id") == "magMemory") drop.add (e);
                    for (auto* e : drop) x.removeChildElement (e, true);
                });
                check (raw (*t, "wetCompVoice") == 0 && raw (*t, "dryCompVoice") == 0 && raw (*t, "wetEqVoice") == 0 && raw (*t, "dryEqVoice") == 0
                       && raw (*t, "magMemory") == 0, "old session: every circuit loads as CLASSIC");
            }
            auto* dtp = fresh.apvts.getParameter ("driveType");
            check (dtp->getText (dtp->convertTo0to1 (3.0f), 20) == "Diode" && dtp->getText (dtp->convertTo0to1 (1.0f), 20) == "Iron"
                   && std::lround (dtp->convertFrom0to1 (1.0f)) == 3, "drive types: Tube / Iron / Tape / Diode");
            auto* op = fresh.apvts.getParameter ("output");
            check (std::abs (op->getValue() - 0.5f) < 1e-6f && std::abs (op->convertFrom0to1 (1.0f) - 24.0f) < 1e-4f,
                   "Output: -24..+24 dB, 0 dB at the middle (knob straight up)");
        }
    }

    // ---- compatibility with v0.1.33, and what the window leaves behind ----
    {
        auto check = [&ok] (bool c, const char* what) { std::printf ("  %-62s %s\n", what, c ? "OK" : "FAIL"); ok &= c; };
        std::printf ("compatibility and window:\n");
        {
            GlowProcessor p; int old = 0, wrong = 0;
            for (auto* prm : p.getParameters())
            {
                const auto id = dynamic_cast<juce::RangedAudioParameter*> (prm)->getParameterID();
                const bool was = std::any_of (std::begin (kParamsV0133), std::end (kParamsV0133), [&id] (const char* o) { return id == o; });
                old += was; wrong += was ? prm->getVersionHint() != 1 : prm->getVersionHint() < 2;
            }
            check (old == (int) std::size (kParamsV0133) && wrong == 0, "AU automation: v0.1.33's 84 parameters on hint 1, all others after");
        }
        auto raw = [] (GlowProcessor& pr, const char* id) { return pr.apvts.getRawParameterValue (id)->load(); };
        auto set = [] (GlowProcessor& pr, const char* id, float v) { auto* rp = pr.apvts.getParameter (id); rp->beginChangeGesture(); rp->setValueNotifyingHost (rp->convertTo0to1 (v)); rp->endChangeGesture(); };
        auto reload = [] (const juce::XmlElement& x) { auto t = std::make_unique<GlowProcessor>(); juce::MemoryBlock mb; juce::AudioProcessor::copyXmlToBinary (x, mb); t->setStateInformation (mb.getData(), (int) mb.getSize()); return t; };
        auto without = [] (GlowProcessor& pr, std::function<bool (const juce::String&)> drop)
        {
            auto x = pr.apvts.copyState().createXml(); juce::Array<juce::XmlElement*> gone;
            for (auto* e : x->getChildWithTagNameIterator ("PARAM")) if (drop (e->getStringAttribute ("id"))) gone.add (e);
            for (auto* e : gone) x->removeChildElement (e, true);
            return x;
        };
        auto newer = [] (const juce::String& id) { return std::none_of (std::begin (kParamsV0133), std::end (kParamsV0133), [&id] (const char* o) { return id == o; }); };
        {   // IRON + Keep Lows
            GlowProcessor p; set (p, "driveType", 1); set (p, "odd", 90);
            check (raw (p, "ironLowsMatch") > 0.5f, "Iron + Keep Lows: a new instance has the right level");
            auto s33 = reload (*without (p, newer)), test4 = reload (*without (p, [] (const juce::String& id) { return id == "ironLowsMatch"; }));
            check (raw (*s33, "ironLowsMatch") < 0.5f, "  a v0.1.33 session keeps the level it was mixed with");
            check (raw (*test4, "ironLowsMatch") > 0.5f, "  a 0.1.33.4 test-build session keeps the right level it had");
            auto again = reload (*s33->apvts.copyState().createXml());
            check (raw (*again, "ironLowsMatch") < 0.5f, "  and still does after saving it here");
            // A/B and undo carry it like any other setting
            s33->switchAB (1); set (*s33, "ironLowsMatch", 1); s33->switchAB (0); const bool a = raw (*s33, "ironLowsMatch") < 0.5f; s33->switchAB (1);
            check (a && raw (*s33, "ironLowsMatch") > 0.5f, "  A/B: each side keeps its own");
            s33->undoManager.clearUndoHistory(); s33->undoManager.beginNewTransaction(); set (*s33, "ironLowsMatch", 0); s33->apvts.copyState(); s33->undoManager.undo();
            check (raw (*s33, "ironLowsMatch") > 0.5f, "  undo brings it back");
            const juce::String name = "ProcTest Old Preset"; const auto file = PresetManager::userFolder().getChildFile (name + PresetManager::kExt);
            p.presets.save (name);
            auto x = juce::XmlDocument::parse (file); juce::Array<juce::XmlElement*> gone;
            for (auto* e : x->getChildWithTagNameIterator ("PARAM")) if (newer (e->getStringAttribute ("id"))) gone.add (e);
            for (auto* e : gone) x->removeChildElement (e, true);
            x->writeTo (file); p.presets.load ("Default"); const bool def = raw (p, "ironLowsMatch") > 0.5f; p.presets.load (name);
            check (def && raw (p, "ironLowsMatch") < 0.5f && raw (p, "odd") > 89.0f && raw (p, "wetEqVoice") < 0.5f, "  a v0.1.33 user preset does too");
            p.presets.remove (name);
        }
        {   // closing the whole window lets go of every solo and mute (heard, not just read back)
            auto level = [] (GlowProcessor& p)
            {
                juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; juce::Random r (5); double sum = 0;
                for (int k = 0; k < 40; ++k)
                {
                    for (int i = 0; i < 512; ++i) for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.1f * (r.nextFloat() - 0.5f));
                    p.processBlock (b, m); if (k >= 20) sum += b.getRMSLevel (0, 0, 512);
                }
                return juce::Decibels::gainToDecibels ((float) sum / 20.0f);
            };
            bool good = true, heard = true;
            for (int what = 0; what < 4; ++what)
            {
                GlowProcessor p; set (p, "autoGain", 0); p.setPlayConfigDetails (2, 2, 48000.0, 512); p.prepareToPlay (48000.0, 512);
                const float before = level (p);
                std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
                if (what == 0) p.setEqSolo (2, 0);                       // S
                if (what == 1) p.setEqMutes (2, 8);                      // M
                if (what == 2) p.setEqSolo (3, 1);                       // Shift-drag on the pre EQ, mouse still down
                if (what == 3) { p.setEqSolo (1, 2); p.setEqMutes (1, 3); }
                heard = heard && std::abs (level (p) - before) > 1.0f;
                ed.reset(); level (p);
                good = good && std::abs (level (p) - before) < 0.05f;
            }
            check (heard && good, "closing the window ends every solo and mute, Shift-drag too");
        }
        {   // the analyser follows the host's sample rate while the window is open
            GlowProcessor p; std::atomic<bool> on { true }; double rate = 48000.0;
            EqPanel panel (p.apvts, "wet", "WET", EqPanel::Live { &p.strip (true).tapPre, &p.strip (true).tapPost, &p.sidechainTap(), [&rate] { return rate; },
                           [] (int) { return 0.0f; }, [] (int) { return 0.0f; }, [] { return false; }, &on });
            panel.setSize (1100, 440); panel.refresh(); bool good = std::abs (panel.analyserRate() - 48000.0) < 1.0;
            for (double r : { 96000.0, 44100.0, 88200.0 }) { rate = r; panel.refresh(); good = good && std::abs (panel.analyserRate() - r) < 1.0; }
            check (good, "the analyser follows a sample-rate change with the window open");
        }
        {
            GlowProcessor p; auto* at = p.apvts.getParameter ("wetEqDynAttack2");
            check (at->getText (at->convertTo0to1 (0.1f), 20) == "0.70 ms" && at->getText (at->convertTo0to1 (5.0f), 20) == "5.0 ms"
                   && std::abs (at->getNormalisableRange().start - 0.1f) < 1e-6f, "band Attack shows the time it runs at (range unchanged)");
        }
    }

    // ---- Drive glow meter ----
    {
        std::printf ("drive glow meter (distortion re. clean signal, dB):\n");
        auto measure = [] (float drive, float levelDb)
        {
            GlowProcessor p;
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            auto* rp = p.apvts.getParameter ("drive"); rp->setValueNotifyingHost (rp->convertTo0to1 (drive));
            juce::Random rnd (7);
            juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
            float mx = 0.0f;
            for (int k = 0; k < 200; ++k)
            {
                const float a = juce::Decibels::decibelsToGain (levelDb) * 1.7f;
                for (int i = 0; i < 512; ++i) { const float v = a * (rnd.nextFloat() * 2.0f - 1.0f); b.setSample (0, i, v); b.setSample (1, i, v); }
                if (levelDb < -200.0f) b.clear();
                p.processBlock (b, m);
                if (k > 20) mx = juce::jmax (mx, p.takeDrivenness());
            }
            return mx > 0.0f ? 10.0f * std::log10 (mx) : -999.0f;
        };
        const float quiet = measure (10.0f, -30.0f), mid = measure (25.0f, -18.0f), hot = measure (90.0f, -12.0f), silent = measure (90.0f, -999.0f);
        std::printf ("  drive 10 @ -30 dBFS: %.1f   drive 25 @ -18: %.1f   drive 90 @ -12: %.1f   silence: %s\n",
                     quiet, mid, hot, silent < -900.0f ? "none" : "SIGNAL?!");
        const bool good = quiet < mid && mid < hot && hot > -6.0f && quiet < -30.0f && silent < -900.0f;
        std::printf ("  ordering and range %s\n", good ? "OK" : "FAIL");
        ok &= good;
    }

    std::printf (ok ? "ALL OK\n" : "FAILURES\n");
    return ok ? 0 : 1;
}
