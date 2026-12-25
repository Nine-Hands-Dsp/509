#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "../engines/premix/PluginProcessor.h"
#include "../engines/compmix/PluginProcessor.h"
#include "../engines/qmix/PluginProcessor.h"
#include "../engines/lmix/PluginProcessor.h"
#include "NineHandsSize.h"

//==============================================================================
//  509 (NINE HANDS | DSP) : tranche de console série 500
//  PreMix -> CompMix -> QMix -> LMix (ordre libre). Les quatre moteurs sont ceux des plugins d'origine,
//  inchangés : 509 les fait tourner à la suite, expose leurs réglages au DAW et ajoute TRIM d'entrée / sortie,
//  vumètres, presets de tranche, A/B et annulation.
//==============================================================================
class NineProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    NineProcessor();
    ~NineProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentPreset.load(); }
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //------------------------------------------------------------------ modules
    enum Mod { mPre = 0, mComp, mEq, mLim, kMods };
    static const char* modName (int m);
    PreMixProcessor  pre;
    CompMixProcessor comp;
    QmixProcessor    eq;
    LmixProcessor    lim;
    juce::AudioProcessor& child (int m);
    juce::AudioProcessorValueTreeState& tree (int m);
    juce::RangedAudioParameter* param (int m, const juce::String& id);
    float value (int m, const juce::String& id);                    // valeur réelle
    void  setValue (int m, const juce::String& id, float real);      // thread de messages
    bool  moduleOn (int m) { return value (m, "power") > 0.5f; }

    // ordre de la chaîne : slot -> module (4 x 2 bits dans un seul atomique : jamais lu à moitié)
    void setOrder (const std::array<int, kMods>&);
    std::array<int, kMods> getOrder() const;          // ordre demandé (celui que l'interface affiche)

    // actions qui changent beaucoup de choses à la fois (preset, A/B, annuler, suréchantillonnage) :
    // la sortie descend en 5 ms, l'action est faite pendant le silence, puis la sortie remonte (aucun clic)
    void runMuted (std::function<void()> action);

    //------------------------------------------------------------------ QMix dans 509 : quatre bandes (LOW, L-MID, H-MID, HIGH)
    std::atomic<int> eqBand { 2 };
    void initEqBands();
    static juce::String eqId (int band, const char* what) { return QmixProcessor::bandId (band, what); }

    //------------------------------------------------------------------ TRIM et mesures
    juce::AudioParameterFloat* trimIn = nullptr;
    juce::AudioParameterFloat* trimOut = nullptr;
    std::atomic<float> inPeak[2], outPeak[2];        // crête depuis la dernière lecture (linéaire)
    std::atomic<bool>  inClip { false }, outClip { false };
    std::atomic<float> outRmsDb { -100.0f };
    std::atomic<float> outShortTerm { -200.0f };      // sonie court terme de la sortie (LUFS)

    //------------------------------------------------------------------ qualité (suréchantillonnage des moteurs)
    std::atomic<int> quality { 1 };                  // 0 = 1x, 1 = 4x
    void applyQuality (int q);

    //------------------------------------------------------------------ interface
    NineHandsSize::OwnSize ownSize;          // taille choisie pour cette fenêtre, enregistrée avec le projet
    std::atomic<int> glowIdx { 2 };                  // 25 / 50 / 75 / 100 %

    //------------------------------------------------------------------ presets de tranche
    struct Preset { const char* name; std::vector<std::tuple<int, const char*, float>> values; int eqFlavour; };
    static const std::vector<Preset>& factoryPresets();
    void loadFactoryPreset (int index);
    void resetAllToDefaults();
    std::atomic<int> currentPreset { 0 };
    std::atomic<bool> presetDirty { false };
    std::atomic<int> presetSerial { 0 };    // +1 à chaque preset chargé : son nom tout de suite
    std::atomic<int> loadSerial { 0 };      // +1 quand tous les réglages changent d'un coup (preset, A / B, annulation) : pas de ligne d'état pour chacun
    juce::String presetName { "Default" };
    juce::ValueTree saveTree (bool withUi) const;
    void loadTree (const juce::ValueTree&, bool withUi);
    juce::File userPresetFolder() const;

    //------------------------------------------------------------------ A / B et annulation (thread de messages)
    int abSlot = 0;
    juce::ValueTree abState[2];
    void switchAB (int slot);
    void copyAB();
    void pushUndo();
    bool undo();
    bool redo();
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }

    //------------------------------------------------------------------ MIDI Learn (délégué au moteur qui possède le réglage)
    void learn (int m, const juce::String& id);
    void clearMidi (int m, const juce::String& id);
    int  ccFor (int m, const juce::String& id);
    void cancelLearn();
    bool learning() const;

    // module et identifiant d'un paramètre exposé au DAW (proxy)
    struct Proxy;
    std::vector<Proxy*> proxies;

private:
    void timerCallback() override;
    static int packOrder (const std::array<int, kMods>& o) { return o[0] | (o[1] << 2) | (o[2] << 4) | (o[3] << 6); }
    static std::array<int, kMods> unpackOrder (int v) { return { v & 3, (v >> 2) & 3, (v >> 4) & 3, (v >> 6) & 3 }; }
    std::atomic<int> orderTarget { 0 | (1 << 2) | (2 << 4) | (3 << 6) }, orderActive { 0 | (1 << 2) | (2 << 4) | (3 << 6) };

    // sortie : fondu pour les changements d'ordre et les actions en silence
    float outFade = 1.0f;
    int silentHold = 0;
    std::atomic<bool> holdMute { false }, silentNow { false };
    std::vector<std::function<void()>> mutedActions;   // thread de messages
    double settleUntil = 0.0;
    std::atomic<double> lastAudioMs { 0.0 };

    // mise en veille des modules éteints : 509 ne les calcule plus et les remplace par un retard exact
    static constexpr int kHist = 16384;
    struct Sleep
    {
        juce::AudioBuffer<float> hist;     // entrée du module (anneau)
        int w = 0;                         // position d'écriture
        bool sleeping = false;
        int delay = 0;                     // latence du module au moment de la mise en veille
        int offFor = 0;                    // échantillons depuis l'arrêt
        int xf = 0, xfLen = 1;             // fondu retard -> module au réveil
    } sleepSt[kMods];
    juce::AudioBuffer<float> prime, dryTmp, monoWork, oneSample;
    std::atomic<bool> wakeAll { false };
    bool wakeNow = false;
    void moduleBlock (int m, juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi);
    void addProxies (int m, const juce::String& prefix, const juce::String& title, std::function<bool (const juce::String&)> keep);
    std::vector<juce::ValueTree> undoStack, redoStack;
    juce::LinearSmoothedValue<float> gIn, gOut;
    lmix::Loudness loud;
    double sr = 48000.0;
    int maxBlock = 512;
    bool loadingState = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NineProcessor)
};
