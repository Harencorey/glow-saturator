#pragma once
// Every parameter of the public v0.1.33. These keep version hint 1 for good, and nothing newer may use it:
// that is what keeps Audio Unit automation in old sessions on the right parameter (see createLayout()).
inline const char* const kParamsV0133[] {
    "drive", "driveType", "even", "odd", "density", "hpf", "hpfSlopeSel", "keepLows", "output", "inputGain", "mix",
    "autoGain", "envAmount", "envSpeed", "preEqOn", "preEqLink", "preEqFreq2", "preEqGain2", "preEqQ2", "preEqQ4",
    "preEqFreq4", "preEqGain4", "preEqBand2On", "preEqBand4On", "dryEqOn", "dryEqFreq1", "dryEqGain1", "dryEqQ1",
    "dryEqFreq2", "dryEqGain2", "dryEqQ2", "dryEqFreq3", "dryEqGain3", "dryEqQ3", "dryEqFreq4", "dryEqGain4",
    "dryEqQ4", "dryEqLowShelf", "dryEqHighShelf", "dryEqBand1On", "dryEqBand2On", "dryEqBand3On", "dryEqBand4On",
    "dryCompOn", "dryCompInput", "dryCompAttack", "dryCompRelease", "dryCompRatio", "dryCompOutput", "dryCompColour",
    "dryCompHpf", "dryCompFirst", "dryCompAuto", "dryCompMix", "wetEqOn", "wetEqFreq1", "wetEqGain1", "wetEqQ1",
    "wetEqFreq2", "wetEqGain2", "wetEqQ2", "wetEqFreq3", "wetEqGain3", "wetEqQ3", "wetEqFreq4", "wetEqGain4",
    "wetEqQ4", "wetEqLowShelf", "wetEqHighShelf", "wetEqBand1On", "wetEqBand2On", "wetEqBand3On", "wetEqBand4On",
    "wetCompOn", "wetCompInput", "wetCompAttack", "wetCompRelease", "wetCompRatio", "wetCompOutput", "wetCompColour",
    "wetCompHpf", "wetCompFirst", "wetCompAuto", "wetCompMix"
};
