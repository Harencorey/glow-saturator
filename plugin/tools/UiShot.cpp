// GlowShot outdir: renders the main window, the Wet EQ drawer and the Wet Comp drawer to PNG.
#include "PluginProcessor.h"
#include "PluginEditor.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : ".");
    GlowProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    auto set = [&p] (const char* id, float v) { auto* rp = p.apvts.getParameter (id); rp->setValueNotifyingHost (rp->convertTo0to1 (v)); };
    set ("driveType", 2); set ("wetEqOn", 1); set ("wetEqVoice", 3); set ("wetEqGain1", 6); set ("wetEqGain4", 4); set ("wetEqGain3", -3); set ("wetCompOn", 1);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* glow = dynamic_cast<GlowEditor*> (ed.get());
    auto shot = [&] (const char* name)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
        const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.5f);
        auto f = dir.getChildFile (name); f.deleteFile();
        juce::FileOutputStream os (f); juce::PNGImageFormat().writeImageToStream (img, os);
    };
    shot ("ui_main.png");
    glow->togglePanel ("wet", ModuleIcon::Kind::eq);   shot ("ui_eq.png");
    glow->togglePanel ("wet", ModuleIcon::Kind::comp); shot ("ui_comp.png");
    return 0;
}
