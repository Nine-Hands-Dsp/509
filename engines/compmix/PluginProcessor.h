#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include "OptoDsp.h"

//==============================================================================
//  CompMix (NINE HANDS | DSP) : compresseur optique façon LA-2A / LALA,
//  mode multibande 4 bandes (phase minimale LR4 ou phase linéaire)
//==============================================================================
class CompMixProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    static constexpr int kBands = 4;

    CompMixProcessor();
    ~CompMixProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return false; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return juce::jmax (0, currentPreset.load()); }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //------------------------------------------------------------------ paramètres
    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static juce::String bandId (int band, const char* what) { return "b" + juce::String (band + 1) + "_" + what; }

    std::atomic<float>* pPower = nullptr, *pGain = nullptr, *pPeak = nullptr, *pLimit = nullptr, *pHf = nullptr, *pHpf = nullptr,
                      *pMix = nullptr, *pOut = nullptr, *pOs = nullptr, *pMulti = nullptr, *pPhase = nullptr, *pXo[3] {};
    struct BandParams { std::atomic<float>* pr = nullptr, *gain = nullptr, *mix = nullptr, *limit = nullptr, *solo = nullptr, *bypass = nullptr; };
    BandParams band[kBands];
    std::array<float, 3> crossovers() const;   // triées, en Hz

    //------------------------------------------------------------------ mesures (thread audio -> interface)
    std::atomic<float> grDb { 0.0f };                  // réduction de gain (mono : la cellule ; multi : la plus forte)
    std::atomic<float> bandGrDb[kBands];
    std::atomic<float> outRms { 0.0f };                 // niveau efficace du dernier bloc (linéaire)
    std::atomic<double> currentRate { 48000.0 };

    static constexpr int kFifoSize = 1 << 15;
    struct Fifo
    {
        juce::AbstractFifo fifo { kFifoSize };
        std::vector<float> data = std::vector<float> ((size_t) kFifoSize, 0.0f);
        void push (const float* x, int n);
        int  pull (float* dst, int n);
    };
    Fifo postFifo;

    //------------------------------------------------------------------ réglages d'interface (enregistrés avec le projet)
    std::atomic<int> uiSizeIdx { -1 };    // -1 = taille par défaut (60 %)
    std::atomic<int> glowIdx { 3 };       // 25 / 50 / 75 / 100 %
    std::atomic<int> meterMode { 0 };     // GR / +4 / +10
    std::atomic<int> selectedBand { 0 };
    std::atomic<int> currentPreset { 0 };
    std::atomic<bool> presetDirty { false };
    juce::String presetName { "Default" };

    //------------------------------------------------------------------ presets
    struct FactoryPreset { const char* name; std::vector<std::pair<const char*, float>> values; };
    static const std::vector<FactoryPreset>& factoryPresets();
    void loadFactoryPreset (int index);
    juce::ValueTree savePresetTree() const;
    void loadPresetTree (const juce::ValueTree& t, const juce::String& name);
    void setParam (const juce::String& id, float realValue);   // thread de messages uniquement

    //------------------------------------------------------------------ MIDI Learn (aucun CC par défaut)
    static constexpr int kMaxParams = 64;
    std::atomic<int> learnParam { -1 };
    std::atomic<int> ccMap[128];
    std::atomic<int> lastLearnedCc { -1 };
    int  paramIndexOf (const juce::String& id) const;
    int  ccForParam (int paramIndex) const;
    void clearMidiFor (int paramIndex);

    int latencyFor (bool multi, int phase, bool os) const;

private:
    void timerCallback() override;
    std::atomic<float> pendingValue[kMaxParams];
    std::atomic<bool>  pendingSet[kMaxParams];
    std::atomic<int>   ccMin[128], ccMax[128];

    double sr = 48000.0;
    int maxBlock = 512;

    // détecteurs : passe-haut + accentuation des aigus (une paire par bande, la 0 sert aussi au mode simple)
    cm::Biquad scHpf[kBands][2], scHf[kBands];
    float lastHpf = -1.0f, lastHf = -1.0f;
    cm::OptoCell cell[kBands];
    double cellGain[kBands] { 1, 1, 1, 1 };
    cm::OptoCell single;
    double singleGain = 1.0;

    // séparation des bandes
    cm::LR4 xoMin[3];
    cm::LR4 apLow3, apHigh1;     // compensation de phase (bandes basses / hautes)
    std::array<float, 3> designedXo { 0, 0, 0 };
    std::unique_ptr<juce::dsp::Convolution> lpConv[3];
    std::array<float, 3> firXo { -1, -1, -1 };
    int firLen = 4097;
    std::atomic<bool> firReady { false };
    double lastXoChange = 0.0;
    std::array<float, 3> pendingFirXo { 0, 0, 0 };
    void designFir (const std::array<float, 3>& xo);
    juce::AudioBuffer<float> lpBuf[3], bandBuf[kBands], xDelay;
    int xDelayPos = 0;

    // lampes + suréchantillonnage
    cm::TubeStage tube1x, tube4x;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    int osLatency = 0;

    // chemin sec retardé (MIX, POWER)
    juce::AudioBuffer<float> dryDelay, dryBuf, wetBuf;
    int dryPos = 0;
    int activeLatency = 0;
    int lastMulti = -1, lastPhase = -1, lastOs = -1;
    int fadeIn = 0;
    double lastOut[2] { 0, 0 }, holdOut[2] { 0, 0 };

    // valeurs lissées
    double sGain = 1, sOut = 1, sMix = 1, sPower = 1, sPeak = 0;
    double sBandMakeup[kBands] { 1, 1, 1, 1 }, sBandMix[kBands] { 1, 1, 1, 1 }, sBandPr[kBands] { 1, 1, 1, 1 }, sBandOn[kBands] { 1, 1, 1, 1 };
    std::vector<float> monoTmp;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompMixProcessor)
};
