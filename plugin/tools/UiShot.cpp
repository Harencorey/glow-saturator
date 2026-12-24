// GlowShot outdir: renders the main window, the Wet EQ drawer and the Wet Comp drawer to PNG.
#include "PluginProcessor.h"
#include "PluginEditor.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : ".");
    GlowProcessor p;
    p.enableAllBuses();
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    auto set = [&p] (const char* id, float v) { auto* rp = p.apvts.getParameter (id); rp->setValueNotifyingHost (rp->convertTo0to1 (v)); };
    set ("driveType", 2); set ("wetEqOn", 1); set ("wetEqVoice", 1); set ("wetEqLowShelf", 0); set ("wetEqFreq1", 60); set ("wetEqDynRange1", -9); set ("wetEqDynExt1", 1); set ("wetEqGain4", 4); set ("wetEqGain3", 0); set ("wetEqDynRange3", -8); set ("wetEqDynSpectral3", 1); set ("wetEqDynRange3", -12); set ("wetEqDynSens3", 60); set ("wetEqFreq3", 2800); set ("wetEqQ3", 0.6f);
    set ("wetEqBand5On", 1); set ("wetEqFreq5", 220); set ("wetEqGain5", -4); set ("wetCompExt", 1); set ("wetCompOn", 1);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* glow = dynamic_cast<GlowEditor*> (ed.get());
    auto shot = [&] (const char* name)
    {
        // a bass-ish noise, with a 60 Hz "kick" on the sidechain
        juce::Random rnd (3); juce::MidiBuffer m; float lp = 0.0f; double ph = 0.0, rp1 = 0.0, rp2 = 0.0;
        for (int k = 0; k < 60; ++k)
        {
            juce::AudioBuffer<float> b (4, 512);
            for (int i = 0; i < 512; ++i)
            {
                lp += 0.03f * (rnd.nextFloat() * 2.0f - 1.0f - lp); ph += 60.0 / 48000.0;
                rp1 += 1800.0 / 48000.0; rp2 += 3900.0 / 48000.0;
                const float v = lp + 0.06f * (float) (std::sin (juce::MathConstants<double>::twoPi * rp1) + std::sin (juce::MathConstants<double>::twoPi * rp2));
                b.setSample (0, i, v); b.setSample (1, i, v);
                const float kick = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * ph);
                b.setSample (2, i, kick); b.setSample (3, i, kick);
            }
            p.processBlock (b, m);
            if (k % 6 == 5) juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
        }
        const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.5f);
        auto f = dir.getChildFile (name); f.deleteFile();
        juce::FileOutputStream os (f); juce::PNGImageFormat().writeImageToStream (img, os);
    };
    if (argc > 2 && juce::String (argv[2]) == "pre")   // the pre-sat EQ: as it starts, with bands added, and in the big editor
    {
        set ("driveType", 0); set ("wetEqOn", 0); set ("wetCompOn", 0); shot ("ui_pre_start.png");
        set ("hpf", 60); set ("preEqOn", 1); set ("preEqGain2", 4); set ("preEqGain4", -5); set ("preEqBand1On", 1); set ("preEqFreq1", 180); set ("preEqGain1", -6); set ("preEqQ1", 2);
        set ("preEqBand5On", 1); set ("preEqFreq5", 3200); set ("preEqGain5", 7); set ("preEqQ5", 3); set ("preEqLink", 1);
        p.setDelta (true); shot ("ui_pre_bands.png");
        glow->togglePanel ("pre", ModuleIcon::Kind::eq); shot ("ui_pre_big.png");
        return 0;
    }
    shot ("ui_main.png");
    if (argc > 2) { set ("wetEqLowShelf", 1); for (auto* id : { "wetEqGain1", "wetEqGain3", "wetEqGain4", "wetEqGain5", "wetEqDynRange1", "wetEqBand5On" }) set (id, 0); }   // empty EQ
    glow->togglePanel ("wet", ModuleIcon::Kind::eq);   shot ("ui_eq.png");
    set ("wetEqDynRange1", 0); set ("wetEqGain1", 0); set ("wetEqGain5", 0); set ("wetEqBand5On", 0);   // reopen on the spectral band
    glow->togglePanel ("wet", ModuleIcon::Kind::eq); glow->togglePanel ("wet", ModuleIcon::Kind::eq); shot ("ui_spectral.png");
    // one of each: low cut, notch, a big boost (the scale zooms out), tilt
    for (auto* id : { "wetEqDynRange3", "wetEqDynSpectral3" }) set (id, 0);
    set ("wetEqType1", 5); set ("wetEqFreq1", 60); set ("wetEqQ1", 0.707f); set ("wetEqGain2", 16); set ("wetEqFreq2", 400); set ("wetEqType3", 8); set ("wetEqFreq3", 1500); set ("wetEqQ3", 4);
    glow->togglePanel ("wet", ModuleIcon::Kind::eq); glow->togglePanel ("wet", ModuleIcon::Kind::eq); shot ("ui_types.png");
    glow->togglePanel ("wet", ModuleIcon::Kind::comp); shot ("ui_comp.png");
    return 0;
}
