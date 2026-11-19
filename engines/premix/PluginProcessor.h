#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include "ConsoleDsp.h"

//==============================================================================
//  PreMix (NINE HANDS | DSP) : préampli de console analogique et numérique,
//  dans l'esprit de KONSOL d'Analog Obsession, avec la couleur des consoles
//  Neve VR Legend et SSL 4000 G
//==============================================================================
class PreMixProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    PreMixProcessor();
    ~PreMixProcessor() override;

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
    std::atomic<float>* pPower = nullptr, *pIn = nullptr, *pOut = nullptr, *pModel = nullptr, *pBus = nullptr, *pXfmr = nullptr,
                      *pHpf = nullptr, *pLow = nullptr, *pHigh = nullptr, *pMix = nullptr, *pOs = nullptr, *pAuto = nullptr;

    //------------------------------------------------------------------ mesures (thread audio -> interface)
    std::atomic<float> outRms { 0.0f }, inRms { 0.0f };   // niveau efficace du dernier bloc (linéaire) ; entrée = après INPUT
    std::atomic<float> heat { 0.0f };                       // 0..1 : à quel point le préampli est poussé
    std::atomic<double> currentRate { 48000.0 };
    std::atomic<int> osFactorShown { 4 };   // facteur réel de suréchantillonnage (affiché sur le bouton)

    //------------------------------------------------------------------ réglages d'interface (enregistrés avec le projet)
    std::atomic<int> uiSizeIdx { -1 };    // -1 = taille par défaut (60 %)
    std::atomic<int> glowIdx { 3 };       // 25 / 50 / 75 / 100 %
    std::atomic<int> meterMode { 1 };     // 0 = entrée, 1 = sortie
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
    static constexpr int kMaxParams = 32;
    std::atomic<int> learnParam { -1 };
    std::atomic<int> ccMap[128];
    std::atomic<int> lastLearnedCc { -1 };
    int  paramIndexOf (const juce::String& id) const;
    int  ccForParam (int paramIndex) const;
    void clearMidiFor (int paramIndex);

private:
    void timerCallback() override;
    std::atomic<float> pendingValue[kMaxParams];
    std::atomic<bool>  pendingSet[kMaxParams];
    std::atomic<int>   ccMin[128], ccMax[128];

    double sr = 48000.0;
    int maxBlock = 512;

    // deux tranches de console : la nouvelle configuration (modèle, BUS, XFMR) entre en fondu enchaîné
    pm::Strip strip[2];
    int active = 0;
    int xfadeLeft = 0, xfadeLen = 1;
    int cfgModel = -1, cfgBus = -1, cfgXfmr = -1, cfgOs = -1;
    void configureStrip (pm::Strip& s, int model, bool bus, bool xfmr, bool osOn);

    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    int osLatency = 0;
    int osFactor = 4;
    static std::unique_ptr<juce::dsp::Oversampling<float>> makeOversampler (int stages, int block);
    int activeLatency = 0;
    int fadeIn = 0;

    // chemin sec retardé (MIX, POWER)
    juce::AudioBuffer<float> dryDelay, dryBuf, wetBuf, altBuf;
    int dryPos = 0;

    // valeurs lissées
    double sIn = 1, sOut = 1, sMix = 1, sPower = 1;
    float sHpf = 20, sLow = 0, sHigh = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PreMixProcessor)
};
