#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "GlowDSP.h"
#include "PresetManager.h"

class GlowProcessor : public juce::AudioProcessor
{
public:
    GlowProcessor();
    ~GlowProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    // Bypass keeps the same latency as processing, so toggling bypass never shifts the track
    // in time against other tracks (which would comb-filter on shared sources).
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlockBypassed;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::UndoManager undoManager;   // the editor's Undo / Redo (parameter changes)
    // editor view state, kept with the session (not parameters, not undoable): open sections + size
    // the editor's view (saved with the session; hosts may restore it off the message thread)
    std::atomic<float> uiScale { 0.9f };
    juce::AudioProcessorValueTreeState apvts;
    PresetManager presets { apvts };

    // A/B compare: two complete settings slots (message thread). The current one is live in apvts.
    int getAB() const { return abSel; }
    void switchAB (int target)
    {
        if (target == abSel || target < 0 || target > 1) return;
        abSlot[(size_t) abSel] = apvts.copyState();
        if (abSlot[(size_t) target].isValid()) apvts.replaceState (abSlot[(size_t) target].createCopy());
        abSel = target;   // a fresh slot starts as a copy of the other one
        undoManager.clearUndoHistory();
    }

    // meters (message thread)
    float takeInPeak (int c) { return dsp.takeInPeak (c); }
    float takeOutPeak (int c) { return dsp.takeOutPeak (c); }
    void setEqMutes (int path, int mask) { dsp.setEqMutes (path, mask); }
    void setEqSolo (int path, int band) { dsp.setEqSolo (path, band); }
    void setDelta (bool on) { dsp.setDelta (on); }   // for listening only: not a parameter, not saved
    bool getDelta() const { return dsp.getDelta(); }
    void nudgeAutoGain() { dsp.requestAutoRematch(); }
    float dryGainReductionDb() const { return dsp.dryGainReductionDb(); }
    float wetGainReductionDb() const { return dsp.wetGainReductionDb(); }
    float dryMakeupDb() const { return dsp.dryMakeupDb(); }
    float wetMakeupDb() const { return dsp.wetMakeupDb(); }
    // analyser + dynamic EQ readouts
    ChannelStrip& strip (bool wet) { return dsp.strip (wet); }
    SpectrumTap& sidechainTap() { return dsp.tapSc; }
    SpectrumTap& preEqTap (bool after) { return after ? dsp.tapPreOut : dsp.tapPreIn; }
    bool hasSidechain() const { return dsp.hasSidechain(); }
    std::atomic<bool> showAnalyser { true };      // Dry / Wet EQ; remembered while the plug-in is loaded
    std::atomic<bool> showPreAnalyser { true };   // pre-sat EQ; saved with the session, like the window size
    float autoGainDb() const { return dsp.getAutoGainDb(); }
    float takeDrivenness() { return dsp.takeDrivenness(); }
    float modulatedDrive() const { return dsp.getModulatedDrive(); }
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    GlowDSP dsp;
    int maxBlock = 512;
    std::array<juce::ValueTree, 2> abSlot;
    int abSel = 0;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> bypassDelay { 4096 };
    void feedBypassDelay (juce::AudioBuffer<float>&, bool writeOutput);
    std::atomic<float>* pDrive = nullptr, * pDriveType = nullptr, * pMagMemory = nullptr, * pIronLows = nullptr;
    std::atomic<float>* pEven = nullptr;
    std::atomic<float>* pOdd = nullptr;
    std::atomic<float>* pDensity = nullptr;
    std::atomic<float>* pHpf = nullptr;
    std::atomic<float>* pHpfSlope = nullptr, * pKeepLows = nullptr;
    std::atomic<float>* pOutput = nullptr, * pAuto = nullptr, * pEnvAmt = nullptr, * pEnvSpeed = nullptr;
    std::atomic<float>* pInput = nullptr, * pMix = nullptr;
    std::map<std::string, std::atomic<float>*> preEqP;
    struct PreBand { std::atomic<float>* f = nullptr, * g = nullptr, * q = nullptr, * on = nullptr; };
    std::array<PreBand, EqSettings::kBands> preExtra;   // the added pre-sat bands (slots 2 and 4, M and H, stay empty here)

    // raw parameter pointers for one channel strip ("dry" or "wet")
    struct StripParams
    {
        std::atomic<float>* eqOn = nullptr;
        std::atomic<float>* f[EqSettings::kBands] {}, * g[EqSettings::kBands] {}, * q[EqSettings::kBands] {}, * bandOn[EqSettings::kBands] {};
        std::atomic<float>* dR[EqSettings::kBands] {}, * dT[EqSettings::kBands] {}, * dA[EqSettings::kBands] {}, * dRel[EqSettings::kBands] {}, * dX[EqSettings::kBands] {}, * dS[EqSettings::kBands] {}, * dN[EqSettings::kBands] {}, * type[EqSettings::kBands] {};
        std::atomic<float>* compExt = nullptr;
        std::atomic<float>* lowShelf = nullptr, * highShelf = nullptr;
        std::atomic<float>* compOn = nullptr, * in = nullptr, * atk = nullptr, * rel = nullptr;
        std::atomic<float>* ratio = nullptr, * out = nullptr, * colour = nullptr, * hpf = nullptr, * mix = nullptr;
        std::atomic<float>* compFirst = nullptr, * compAuto = nullptr;
        std::atomic<float>* eqVoice = nullptr, * compVoice = nullptr, * compEmph = nullptr;
        void bind (juce::AudioProcessorValueTreeState&, const juce::String& prefix);
        void read (ChannelStrip::Settings&) const;
    };
    StripParams dryParams, wetParams;

  public:
    // older sessions/presets: Dry/Wet levels -> Mix (+ Output), Keep Lows off where it wasn't stored
    static void upgradeLegacyValues (std::map<juce::String, float>& realUnits);
  private:

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GlowProcessor)
};
