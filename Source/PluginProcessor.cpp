#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

//==============================================================================
//  Paramètre exposé au DAW qui pilote un réglage d'un des quatre moteurs (automation, gestes, textes)
//==============================================================================
struct NineProcessor::Proxy : public AudioProcessorParameterWithID, private AudioProcessorParameter::Listener
{
    Proxy (const String& pid, const String& nm, int mod, RangedAudioParameter& t)
        : AudioProcessorParameterWithID (ParameterID { pid, 1 }, nm), module (mod), targetId (t.paramID), target (t)
    { target.addListener (this); }
    ~Proxy() override { target.removeListener (this); }

    float getValue() const override            { return target.getValue(); }
    void  setValue (float v) override
    {
        echo() = true;
        target.setValueNotifyingHost (v);
        echo() = false;
    }
    float getDefaultValue() const override      { return target.getDefaultValue(); }
    String getText (float v, int n) const override { return target.getText (v, n); }
    float getValueForText (const String& t) const override { return target.getValueForText (t); }
    int   getNumSteps() const override          { return target.getNumSteps(); }
    bool  isDiscrete() const override           { return target.isDiscrete(); }
    bool  isBoolean() const override            { return target.isBoolean(); }
    String getLabel() const override            { return target.getLabel(); }
    StringArray getAllValueStrings() const override { return target.getAllValueStrings(); }

    const int module;
    const String targetId;

private:
    RangedAudioParameter& target;
    static bool& echo() { thread_local bool e = false; return e; }
    void parameterValueChanged (int, float v) override       { if (! echo()) sendValueChangedMessageToListeners (v); }
    void parameterGestureChanged (int, bool starting) override { if (! echo()) { if (starting) beginChangeGesture(); else endChangeGesture(); } }
};

//==============================================================================
const char* NineProcessor::modName (int m)
{
    static const char* n[kMods] = { "PreMix", "CompMix", "QMix", "LMix" };
    return n[jlimit (0, kMods - 1, m)];
}

NineProcessor::NineProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true))
{
    for (int i = 0; i < kMods; ++i) order[(size_t) i] = i;
    for (int c = 0; c < 2; ++c) { inPeak[c] = 0.0f; outPeak[c] = 0.0f; }

    // TRIM d'entrée et de sortie (509)
    auto db = AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction ([] (float v, int) { return (v > 0.004f ? "+" : "") + String (v, 1); });
    addParameter (trimIn  = new AudioParameterFloat (ParameterID { "trimIn", 1 },  "Trim In",  NormalisableRange<float> (-18.0f, 18.0f, 0.01f), 0.0f, db));
    addParameter (trimOut = new AudioParameterFloat (ParameterID { "trimOut", 1 }, "Trim Out", NormalisableRange<float> (-18.0f, 18.0f, 0.01f), 0.0f, db));

    // réglages des moteurs exposés au DAW (QMix : les quatre bandes de 509 seulement)
    addProxies (mPre,  "pm_", "PreMix",  [] (const String&) { return true; });
    addProxies (mComp, "cm_", "CompMix", [] (const String&) { return true; });
    addProxies (mEq,   "eq_", "QMix",    [] (const String& id)
    {
        if (! id.startsWith ("b")) return true;
        const int b = id.fromFirstOccurrenceOf ("b", false, false).getIntValue();
        return b >= 1 && b <= 4;
    });
    addProxies (mLim,  "lm_", "LMix",    [] (const String&) { return true; });

    initEqBands();
    abState[0] = abState[1] = ValueTree();
}

NineProcessor::~NineProcessor()
{
    for (auto* p : proxies) (void) p;   // détenus par AudioProcessor (addParameter)
}

void NineProcessor::addProxies (int m, const String& prefix, const String& title, std::function<bool (const String&)> keep)
{
    for (auto* p : child (m).getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
            if (keep (rp->paramID))
            {
                auto* px = new Proxy (prefix + rp->paramID, title + " " + rp->getName (64), m, *rp);
                proxies.push_back (px);
                addParameter (px);
            }
}

AudioProcessor& NineProcessor::child (int m)
{
    switch (m) { case mPre: return pre; case mComp: return comp; case mEq: return eq; default: return lim; }
}

AudioProcessorValueTreeState& NineProcessor::tree (int m)
{
    switch (m) { case mPre: return pre.apvts; case mComp: return comp.apvts; case mEq: return eq.apvts; default: return lim.apvts; }
}

RangedAudioParameter* NineProcessor::param (int m, const String& id) { return tree (m).getParameter (id); }

float NineProcessor::value (int m, const String& id)
{
    if (auto* v = tree (m).getRawParameterValue (id)) return v->load();
    return 0.0f;
}

void NineProcessor::setValue (int m, const String& id, float real)
{
    if (auto* p = param (m, id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (real));
        p->endChangeGesture();
    }
}

void NineProcessor::setOrder (const std::array<int, kMods>& o)
{
    std::array<bool, kMods> seen {};
    for (int v : o) { if (! isPositiveAndBelow (v, (int) kMods) || seen[(size_t) v]) return; seen[(size_t) v] = true; }
    for (int i = 0; i < kMods; ++i) order[(size_t) i] = o[(size_t) i];
}

std::array<int, NineProcessor::kMods> NineProcessor::getOrder() const
{
    std::array<int, kMods> o {};
    for (int i = 0; i < kMods; ++i) o[(size_t) i] = order[(size_t) i].load();
    return o;
}

//==============================================================================
//  QMix : quatre bandes fixes (plateau grave, cloche, cloche, plateau aigu)
//==============================================================================
void NineProcessor::initEqBands()
{
    struct B { int type; float f, q; };
    const B b[4] = { { qmix::lowShelf, 90.0f, 0.71f }, { qmix::bell, 250.0f, 1.0f }, { qmix::bell, 3200.0f, 0.9f }, { qmix::highShelf, 9000.0f, 0.71f } };
    for (int i = 0; i < 4; ++i)
    {
        setValue (mEq, eqId (i, "used"), 1.0f);
        setValue (mEq, eqId (i, "on"), 1.0f);
        setValue (mEq, eqId (i, "type"), (float) b[i].type);
        setValue (mEq, eqId (i, "freq"), b[i].f);
        setValue (mEq, eqId (i, "q"), b[i].q);
        setValue (mEq, eqId (i, "gain"), 0.0f);
        setValue (mEq, eqId (i, "dyn"), 0.0f);
    }
    for (int i = 4; i < qmix::kNumBands; ++i) setValue (mEq, eqId (i, "used"), 0.0f);
    eq.phaseMode = qmix::analog;
}

void NineProcessor::applyQuality (int q)
{
    quality = jlimit (0, 1, q);
    setValue (mPre, "os", q == 1 ? 1.0f : 0.0f);
    setValue (mComp, "os", q == 1 ? 1.0f : 0.0f);
    setValue (mLim, "os", q == 1 ? 2.0f : 0.0f);
}

//==============================================================================
void NineProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate; maxBlock = jmax (1, samplesPerBlock);
    for (int m = 0; m < kMods; ++m)
    {
        auto& c = child (m);
        c.setPlayConfigDetails (2, 2, sampleRate, maxBlock);
        c.prepareToPlay (sampleRate, maxBlock);
    }
    loud.prepare (sampleRate);
    gIn.reset (sampleRate, 0.02);  gIn.setCurrentAndTargetValue (Decibels::decibelsToGain (trimIn->get()));
    gOut.reset (sampleRate, 0.02); gOut.setCurrentAndTargetValue (Decibels::decibelsToGain (trimOut->get()));
    int lat = 0;
    for (int m = 0; m < kMods; ++m) lat += child (m).getLatencySamples();
    setLatencySamples (lat);
}

void NineProcessor::releaseResources()
{
    for (int m = 0; m < kMods; ++m) child (m).releaseResources();
}

bool NineProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    if (out != AudioChannelSet::stereo() && out != AudioChannelSet::mono()) return false;
    return in == out;
}

void NineProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (n == 0) return;

    // les moteurs travaillent toujours en stéréo : une piste mono est doublée puis repliée
    const int numCh = buffer.getNumChannels();
    AudioBuffer<float> st;
    AudioBuffer<float>* work = &buffer;
    if (numCh < 2)
    {
        st.setSize (2, n, false, false, true);
        st.copyFrom (0, 0, buffer, 0, 0, n);
        st.copyFrom (1, 0, buffer, 0, 0, n);
        work = &st;
    }

    // TRIM d'entrée + mesure
    gIn.setTargetValue (Decibels::decibelsToGain (trimIn->get()));
    for (int i = 0; i < n; ++i)
    {
        const float g = gIn.getNextValue();
        for (int c = 0; c < 2; ++c) work->getWritePointer (c)[i] *= g;
    }
    for (int c = 0; c < 2; ++c)
    {
        const float pk = work->getMagnitude (c, 0, n);
        if (pk > inPeak[c].load()) inPeak[c] = pk;
        if (pk >= 1.0f) inClip = true;
    }

    // la chaîne
    for (int s = 0; s < kMods; ++s)
        child (order[(size_t) s].load()).processBlock (*work, midi);

    // TRIM de sortie + mesure
    gOut.setTargetValue (Decibels::decibelsToGain (trimOut->get()));
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const float g = gOut.getNextValue();
        for (int c = 0; c < 2; ++c) { auto& x = work->getWritePointer (c)[i]; x *= g; sum += (double) x * x; }
        loud.process (work->getReadPointer (0)[i], work->getReadPointer (1)[i]);
    }
    outShortTerm = (float) loud.shortTerm;
    for (int c = 0; c < 2; ++c)
    {
        const float pk = work->getMagnitude (c, 0, n);
        if (pk > outPeak[c].load()) outPeak[c] = pk;
        if (pk >= 1.0f) outClip = true;
    }
    outRmsDb = (float) Decibels::gainToDecibels (std::sqrt (sum / (2.0 * n)), -100.0);

    if (numCh < 2)
    {
        buffer.copyFrom (0, 0, st, 0, 0, n);
        buffer.addFrom (0, 0, st, 1, 0, n);
        buffer.applyGain (0, 0, n, 0.5f);
    }

    // latence totale de la chaîne (les moteurs la changent avec le suréchantillonnage)
    int lat = 0;
    for (int m = 0; m < kMods; ++m) lat += child (m).getLatencySamples();
    if (lat != getLatencySamples()) setLatencySamples (lat);
}

//==============================================================================
//  Presets de tranche
//==============================================================================
const std::vector<NineProcessor::Preset>& NineProcessor::factoryPresets()
{
    using P = Preset;
    static const std::vector<P> p = {
        { "Default", {}, qmix::flavourClean },
        { "Bus master \xc2\xb7 Rock moderne", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 6.0f }, { mPre, "low", 1.5f }, { mPre, "high", -1.0f }, { mPre, "hpf", 40.0f },
            { mComp, "peak", 42.0f }, { mComp, "gain", 48.0f }, { mComp, "hpf", 90.0f },
            { mEq, "b1_gain", -0.5f }, { mEq, "b2_gain", -1.5f }, { mEq, "b3_gain", 2.5f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 5.5f }, { mLim, "ceiling", -0.3f }, { mLim, "style", 1.0f }, { mLim, "release", 120.0f } }, qmix::flavourCrisp },
        { "Voix pop", {
            { mPre, "model", (float) pm::opamp }, { mPre, "input", 3.0f }, { mPre, "hpf", 90.0f }, { mPre, "high", 1.5f },
            { mComp, "peak", 55.0f }, { mComp, "gain", 52.0f }, { mComp, "hpf", 120.0f },
            { mEq, "b1_gain", -2.0f }, { mEq, "b2_freq", 320.0f }, { mEq, "b2_gain", -2.0f }, { mEq, "b3_freq", 4200.0f }, { mEq, "b3_gain", 2.0f }, { mEq, "b4_gain", 2.5f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 0.0f } }, qmix::flavourClean },
        { "Basse ronde", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 7.0f }, { mPre, "low", 2.0f }, { mPre, "hpf", 30.0f },
            { mComp, "peak", 50.0f }, { mComp, "gain", 50.0f },
            { mEq, "b1_freq", 80.0f }, { mEq, "b1_gain", 1.5f }, { mEq, "b2_freq", 400.0f }, { mEq, "b2_gain", -2.5f }, { mEq, "b3_freq", 1800.0f }, { mEq, "b3_gain", 1.5f }, { mEq, "b4_gain", -2.0f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 4.0f } }, qmix::flavourVintage },
        { "Batterie punchy", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 5.0f }, { mPre, "high", 1.0f },
            { mComp, "peak", 60.0f }, { mComp, "gain", 54.0f }, { mComp, "hpf", 150.0f }, { mComp, "mix", 60.0f },
            { mEq, "b1_gain", 1.0f }, { mEq, "b2_freq", 380.0f }, { mEq, "b2_gain", -3.0f }, { mEq, "b3_freq", 5000.0f }, { mEq, "b3_gain", 2.0f }, { mEq, "b4_gain", 1.5f },
            { mLim, "gain", 4.0f }, { mLim, "ceiling", -0.5f }, { mLim, "style", 1.0f } }, qmix::flavourCrisp },
        { "Master doux", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 2.0f }, { mPre, "bus", 1.0f },
            { mComp, "peak", 30.0f }, { mComp, "gain", 45.0f }, { mComp, "hpf", 100.0f },
            { mEq, "b1_gain", 0.5f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 6.0f } }, qmix::flavourVintage },
    };
    return p;
}

int NineProcessor::getNumPrograms() { return (int) factoryPresets().size(); }
const String NineProcessor::getProgramName (int i)
{
    return isPositiveAndBelow (i, getNumPrograms()) ? String::fromUTF8 (factoryPresets()[(size_t) i].name) : String();
}
void NineProcessor::setCurrentProgram (int i) { if (isPositiveAndBelow (i, getNumPrograms())) loadFactoryPreset (i); }

void NineProcessor::resetAllToDefaults()
{
    for (int m = 0; m < kMods; ++m)
        for (auto* p : child (m).getParameters())
            if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
            {
                if (rp->paramID == "os") continue;               // la qualité reste celle choisie
                rp->beginChangeGesture();
                rp->setValueNotifyingHost (rp->getDefaultValue());
                rp->endChangeGesture();
            }
    initEqBands();
    eq.analogFlavour = qmix::flavourClean;
    trimIn->setValueNotifyingHost (trimIn->convertTo0to1 (0.0f));
    trimOut->setValueNotifyingHost (trimOut->convertTo0to1 (0.0f));
    applyQuality (quality.load());
}

void NineProcessor::loadFactoryPreset (int index)
{
    const auto& fp = factoryPresets();
    if (! isPositiveAndBelow (index, (int) fp.size())) return;
    resetAllToDefaults();
    for (auto& [m, id, v] : fp[(size_t) index].values) setValue (m, id, v);
    eq.analogFlavour = fp[(size_t) index].eqFlavour;
    currentPreset = index;
    presetName = String::fromUTF8 (fp[(size_t) index].name);
    presetDirty = false;
}

File NineProcessor::userPresetFolder() const
{
    auto f = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("NINE HANDS DSP").getChildFile ("509 Presets");
    f.createDirectory();
    return f;
}

//==============================================================================
//  État complet (projet, presets, A/B, annulation)
//==============================================================================
ValueTree NineProcessor::saveTree (bool withUi) const
{
    ValueTree t ("N509");
    t.setProperty ("version", JucePlugin_VersionString, nullptr);
    auto& self = const_cast<NineProcessor&> (*this);
    for (int m = 0; m < kMods; ++m)
    {
        MemoryBlock mb;
        self.child (m).getStateInformation (mb);
        ValueTree c ("Module");
        c.setProperty ("name", modName (m), nullptr);
        c.setProperty ("state", mb.toBase64Encoding(), nullptr);
        t.appendChild (c, nullptr);
    }
    String o;
    for (int i = 0; i < kMods; ++i) o << order[(size_t) i].load() << (i < kMods - 1 ? "," : "");
    t.setProperty ("order", o, nullptr);
    t.setProperty ("trimIn", trimIn->get(), nullptr);
    t.setProperty ("trimOut", trimOut->get(), nullptr);
    t.setProperty ("eqBand", eqBand.load(), nullptr);
    t.setProperty ("quality", quality.load(), nullptr);
    if (withUi)
    {
        t.setProperty ("uiSize", uiSizeIdx.load(), nullptr);
        t.setProperty ("glow", glowIdx.load(), nullptr);
        t.setProperty ("preset", currentPreset.load(), nullptr);
        t.setProperty ("presetName", presetName, nullptr);
        t.setProperty ("presetDirty", presetDirty.load(), nullptr);
        t.setProperty ("abSlot", abSlot, nullptr);
    }
    return t;
}

void NineProcessor::loadTree (const ValueTree& t, bool withUi)
{
    if (! t.hasType ("N509")) return;
    const ScopedValueSetter<bool> svs (loadingState, true);
    for (int m = 0; m < kMods; ++m)
    {
        auto c = t.getChildWithProperty ("name", modName (m));
        if (! c.isValid()) continue;
        MemoryBlock mb;
        if (mb.fromBase64Encoding (c.getProperty ("state").toString()))
            child (m).setStateInformation (mb.getData(), (int) mb.getSize());
    }
    StringArray o; o.addTokens (t.getProperty ("order", "0,1,2,3").toString(), ",", "");
    if (o.size() == kMods) setOrder ({ o[0].getIntValue(), o[1].getIntValue(), o[2].getIntValue(), o[3].getIntValue() });
    trimIn->setValueNotifyingHost (trimIn->convertTo0to1 ((float) t.getProperty ("trimIn", 0.0f)));
    trimOut->setValueNotifyingHost (trimOut->convertTo0to1 ((float) t.getProperty ("trimOut", 0.0f)));
    eqBand = jlimit (0, 3, (int) t.getProperty ("eqBand", 2));
    quality = jlimit (0, 1, (int) t.getProperty ("quality", 1));
    if (withUi)
    {
        uiSizeIdx = (int) t.getProperty ("uiSize", -1);
        glowIdx = jlimit (0, 3, (int) t.getProperty ("glow", 2));
        currentPreset = (int) t.getProperty ("preset", 0);
        presetName = t.getProperty ("presetName", "Default").toString();
        presetDirty = (bool) t.getProperty ("presetDirty", false);
        abSlot = jlimit (0, 1, (int) t.getProperty ("abSlot", 0));
    }
}

void NineProcessor::getStateInformation (MemoryBlock& dest)
{
    auto t = saveTree (true);
    if (abState[0].isValid()) { auto a = abState[0].createCopy(); a.setProperty ("slot", 0, nullptr); ValueTree w ("AB0"); w.appendChild (a, nullptr); t.appendChild (w, nullptr); }
    if (abState[1].isValid()) { auto a = abState[1].createCopy(); a.setProperty ("slot", 1, nullptr); ValueTree w ("AB1"); w.appendChild (a, nullptr); t.appendChild (w, nullptr); }
    if (auto xml = t.createXml()) copyXmlToBinary (*xml, dest);
}

void NineProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto t = ValueTree::fromXml (*xml);
        loadTree (t, true);
        for (int s = 0; s < 2; ++s)
        {
            auto w = t.getChildWithName ("AB" + String (s));
            abState[s] = w.isValid() && w.getNumChildren() > 0 ? w.getChild (0).createCopy() : ValueTree();
        }
        undoStack.clear(); redoStack.clear();
    }
}

//==============================================================================
//  A / B, annulation
//==============================================================================
void NineProcessor::switchAB (int slot)
{
    slot = jlimit (0, 1, slot);
    if (slot == abSlot) return;
    pushUndo();
    abState[abSlot] = saveTree (false);
    abSlot = slot;
    if (abState[slot].isValid()) loadTree (abState[slot], false);
    else abState[slot] = saveTree (false);
}

void NineProcessor::copyAB()
{
    abState[abSlot] = saveTree (false);
    abState[1 - abSlot] = abState[abSlot].createCopy();
}

void NineProcessor::pushUndo()
{
    if (loadingState) return;
    undoStack.push_back (saveTree (false));
    if (undoStack.size() > 64) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

bool NineProcessor::undo()
{
    if (undoStack.empty()) return false;
    redoStack.push_back (saveTree (false));
    auto t = undoStack.back(); undoStack.pop_back();
    loadTree (t, false);
    presetDirty = true;
    return true;
}

bool NineProcessor::redo()
{
    if (redoStack.empty()) return false;
    undoStack.push_back (saveTree (false));
    auto t = redoStack.back(); redoStack.pop_back();
    loadTree (t, false);
    presetDirty = true;
    return true;
}

//==============================================================================
//  MIDI Learn : chaque moteur apprend ses propres réglages (aucun CC par défaut)
//==============================================================================
template <typename F> static void withEngine (NineProcessor& p, int m, F&& f)
{
    switch (m)
    {
        case NineProcessor::mPre:  f (p.pre); break;
        case NineProcessor::mComp: f (p.comp); break;
        case NineProcessor::mEq:   f (p.eq); break;
        default:                   f (p.lim); break;
    }
}

void NineProcessor::learn (int m, const String& id)
{
    cancelLearn();
    withEngine (*this, m, [&] (auto& e) { e.learnParam = e.paramIndexOf (id); });
}

void NineProcessor::clearMidi (int m, const String& id)
{
    withEngine (*this, m, [&] (auto& e) { const int i = e.paramIndexOf (id); if (i >= 0) e.clearMidiFor (i); });
}

int NineProcessor::ccFor (int m, const String& id)
{
    int cc = -1;
    withEngine (*this, m, [&] (auto& e) { const int i = e.paramIndexOf (id); if (i >= 0) cc = e.ccForParam (i); });
    return cc;
}

void NineProcessor::cancelLearn()
{
    pre.learnParam = -1; comp.learnParam = -1; eq.learnParam = -1; lim.learnParam = -1;
}

bool NineProcessor::learning() const
{
    return pre.learnParam.load() >= 0 || comp.learnParam.load() >= 0 || eq.learnParam.load() >= 0 || lim.learnParam.load() >= 0;
}

//==============================================================================
AudioProcessorEditor* NineProcessor::createEditor() { return new NineEditor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new NineProcessor(); }
