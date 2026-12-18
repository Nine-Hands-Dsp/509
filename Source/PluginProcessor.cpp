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
    // les paramètres cibles appartiennent aux moteurs, détruits AVANT les proxies (membres de NineProcessor) :
    // on se désabonne explicitement dans ~NineProcessor, jamais après la mort de la cible
    ~Proxy() override { detach(); }
    void detach() { if (attached) { target.removeListener (this); attached = false; } }
    bool attached = true;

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
    startTimerHz (60);
}

NineProcessor::~NineProcessor()
{
    stopTimer();
    for (auto* p : proxies) p->detach();   // avant la destruction des moteurs (sinon plantage à la suppression du plugin)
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
    orderTarget = packOrder (o);
    // sans audio en cours (chargement du projet), l'ordre s'applique tout de suite ; sinon au creux du fondu
    if (Time::getMillisecondCounterHiRes() - lastAudioMs.load() > 200.0) orderActive = orderTarget.load();
}

std::array<int, NineProcessor::kMods> NineProcessor::getOrder() const { return unpackOrder (orderTarget.load()); }

void NineProcessor::runMuted (std::function<void()> action)
{
    // pas d'audio en cours : rien à masquer
    if (Time::getMillisecondCounterHiRes() - lastAudioMs.load() > 200.0) { action(); return; }
    mutedActions.push_back (std::move (action));
    holdMute = true;
}

void NineProcessor::timerCallback()
{
    const double now = Time::getMillisecondCounterHiRes();
    if (! holdMute.load()) return;
    if (! mutedActions.empty())
    {
        // la sortie est au silence (ou l'audio s'est arrêté entre-temps) : on applique
        if (silentNow.load() || now - lastAudioMs.load() > 200.0)
        {
            auto acts = std::move (mutedActions);
            mutedActions.clear();
            for (auto& a : acts) a();
            wakeAll = true;                                     // les moteurs se reconfigurent pendant le silence
            settleUntil = now + 90.0;                           // fondus internes, latence, nouveaux filtres
        }
        else if (now - lastAudioMs.load() > 200.0) holdMute = false;
        return;
    }
    if (now >= settleUntil) holdMute = false;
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
    q = jlimit (0, 1, q);
    runMuted ([this, q]
    {
        quality = q;
        setValue (mPre, "os", q == 1 ? 1.0f : 0.0f);
        setValue (mComp, "os", q == 1 ? 1.0f : 0.0f);
        setValue (mLim, "os", q == 1 ? 2.0f : 0.0f);
    });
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
    for (auto& z : sleepSt) { z.hist.setSize (2, kHist); z.hist.clear(); z.w = 0; z.sleeping = false; z.offFor = 0; z.xf = 0; }
    prime.setSize (2, kHist);
    dryTmp.setSize (2, maxBlock * 2 + 8);
    monoWork.setSize (2, maxBlock * 2 + 8);
    oneSample.setSize (2, 1);
    outFade = 1.0f;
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
    lastAudioMs = Time::getMillisecondCounterHiRes();
    if (n > maxBlock * 2)                                          // bloc plus grand qu'annoncé : découpé, jamais d'allocation
    {
        for (int s0 = 0; s0 < n; s0 += maxBlock)
        {
            AudioBuffer<float> part (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), s0, jmin (maxBlock, n - s0));
            MidiBuffer none;
            processBlock (part, s0 == 0 ? midi : none);
        }
        return;
    }

    // les moteurs travaillent toujours en stéréo : une piste mono est doublée (tampon réservé d'avance) puis repliée
    const int numCh = buffer.getNumChannels();
    AudioBuffer<float> monoView;
    AudioBuffer<float>* work = &buffer;
    if (numCh < 2)
    {
        monoView.setDataToReferTo (monoWork.getArrayOfWritePointers(), 2, n);
        monoView.copyFrom (0, 0, buffer, 0, 0, n);
        monoView.copyFrom (1, 0, buffer, 0, 0, n);
        work = &monoView;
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

    // la chaîne (ordre lu une seule fois pour tout le bloc)
    wakeNow = wakeAll.exchange (false);
    if (wakeNow) for (auto& z : sleepSt) z.offFor = -(int) (0.5 * sr);   // les modules restent éveillés le temps de se reconfigurer
    const auto ord = unpackOrder (orderActive.load());
    for (int sl = 0; sl < kMods; ++sl) moduleBlock (ord[(size_t) sl], *work, midi);

    // TRIM de sortie, fondu de sortie (changement d'ordre, actions en silence), mesures
    gOut.setTargetValue (Decibels::decibelsToGain (trimOut->get()));
    const bool wantSilence = holdMute.load() || orderTarget.load() != orderActive.load() || silentHold > 0;
    const float step = 1.0f / (float) (0.005 * sr);
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        outFade = wantSilence ? jmax (0.0f, outFade - step) : jmin (1.0f, outFade + step);
        const float g = gOut.getNextValue() * outFade * outFade;
        float* L = work->getWritePointer (0) + i;
        float* R = work->getWritePointer (1) + i;
        *L *= g; *R *= g;
        sum += (double) *L * *L + (double) *R * *R;
        loud.process (*L, *R);
    }
    if (outFade <= 0.0f)
    {
        silentNow = true;
        if (orderTarget.load() != orderActive.load())
        {
            // nouvel ordre : on attend que l'audio encore en route dans les moteurs (leur latence) soit sorti
            orderActive = orderTarget.load();
            silentHold = getLatencySamples() + (int) (0.01 * sr);
        }
        else silentHold = jmax (0, silentHold - n);
    }
    else silentNow = false;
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
        auto* o = buffer.getWritePointer (0);
        const float* a = work->getReadPointer (0); const float* b = work->getReadPointer (1);
        for (int i = 0; i < n; ++i) o[i] = 0.5f * (a[i] + b[i]);
    }

    // latence totale de la chaîne (les moteurs la changent avec le suréchantillonnage)
    int lat = 0;
    for (int m = 0; m < kMods; ++m) lat += child (m).getLatencySamples();
    if (lat != getLatencySamples()) setLatencySamples (lat);
}

// un module de la chaîne : traité normalement, ou en veille (retard exact de sa latence) quand il est éteint depuis 250 ms
void NineProcessor::moduleBlock (int m, AudioBuffer<float>& buf, MidiBuffer& midi)
{
    auto& z = sleepSt[m];
    auto& c = child (m);
    const int n = buf.getNumSamples();
    const bool on = value (m, "power") > 0.5f;

    // historique de l'entrée du module
    for (int ch = 0; ch < 2; ++ch)
    {
        const float* src = buf.getReadPointer (ch);
        float* h = z.hist.getWritePointer (ch);
        const int first = jmin (n, kHist - z.w);
        FloatVectorOperations::copy (h + z.w, src, first);
        if (first < n) FloatVectorOperations::copy (h, src + first, n - first);
    }
    const int w0 = z.w;                         // début du bloc courant dans l'anneau
    z.w = (z.w + n) % kHist;
    auto delayed = [&] (AudioBuffer<float>& dst, int d)      // entrée du module retardée de d échantillons
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* h = z.hist.getReadPointer (ch);
            float* o = dst.getWritePointer (ch);
            int r = ((w0 - d) % kHist + kHist) % kHist;
            for (int i = 0; i < n; ++i) { o[i] = h[r]; if (++r == kHist) r = 0; }
        }
    };

    if (z.sleeping)
    {
        // en veille tant que le module est éteint, que rien ne doit se reconfigurer et que sa latence n'a pas changé
        if (! on && ! wakeNow && c.getLatencySamples() == z.delay)
        {
            // le MIDI appris (un footswitch qui rallume le module, par exemple) arrive quand même au moteur
            if (! midi.isEmpty()) { oneSample.clear(); c.processBlock (oneSample, midi); }
            delayed (buf, z.delay);
            return;
        }
        // réveil : le moteur est réchauffé sur l'audio récent (filtres, enveloppes, lignes à retard), puis repris en fondu
        const int P = jlimit (0, kHist - n - 1, z.delay + 2048);
        int r = ((w0 - P) % kHist + kHist) % kHist;
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* h = z.hist.getReadPointer (ch);
            float* o = prime.getWritePointer (ch);
            int rr = r;
            for (int i = 0; i < P; ++i) { o[i] = h[rr]; if (++rr == kHist) rr = 0; }
        }
        MidiBuffer none;
        for (int s0 = 0; s0 < P; s0 += maxBlock)
        {
            AudioBuffer<float> part (prime.getArrayOfWritePointers(), 2, s0, jmin (maxBlock, P - s0));
            c.processBlock (part, none);
        }
        z.sleeping = false;
        z.xfLen = jmax (1, (int) (0.02 * sr)); z.xf = z.xfLen;
        z.offFor = 0;
    }

    // module éveillé
    const int xf0 = z.xf;
    AudioBuffer<float> dry;
    if (xf0 > 0) { dry.setDataToReferTo (dryTmp.getArrayOfWritePointers(), 2, n); delayed (dry, z.delay); }
    c.processBlock (buf, midi);
    if (xf0 > 0)
    {
        for (int i = 0; i < n; ++i)
        {
            const float a = 1.0f - (float) jmax (0, z.xf - i) / (float) z.xfLen;
            for (int ch = 0; ch < 2; ++ch)
            {
                float* o = buf.getWritePointer (ch);
                o[i] = dry.getSample (ch, i) + a * (o[i] - dry.getSample (ch, i));
            }
        }
        z.xf = jmax (0, z.xf - n);
    }

    // mise en veille : éteint depuis 250 ms (fondu interne du moteur terminé), latence connue et raisonnable
    if (on) z.offFor = 0;
    else
    {
        z.offFor += n;
        const int lat = c.getLatencySamples();
        if (z.offFor > (int) (0.25 * sr) && lat < kHist - 4 * maxBlock && ! isNonRealtime())
        {
            z.sleeping = true;
            z.delay = lat;
        }
    }
}

//==============================================================================
//  Presets de tranche
//==============================================================================
const std::vector<NineProcessor::Preset>& NineProcessor::factoryPresets()
{
    using P = Preset;
    // nom = « Catégorie · Preset » : le menu range chaque catégorie dans un sous-menu
    // QMix : b1 plateau grave 90 Hz, b2 cloche 250 Hz, b3 cloche 3,2 kHz, b4 plateau aigu 9 kHz (sauf mention)
    static const std::vector<P> p = {
        { "Default", {}, qmix::flavourClean },

        // ---------------------------------------------------------------- voix
        { "Voix \xc2\xb7 Pop", {
            { mPre, "model", (float) pm::opamp }, { mPre, "input", 3.0f }, { mPre, "hpf", 90.0f }, { mPre, "high", 1.5f },
            { mComp, "peak", 55.0f }, { mComp, "gain", 52.0f }, { mComp, "hpf", 120.0f },
            { mEq, "b1_gain", -2.0f }, { mEq, "b2_freq", 320.0f }, { mEq, "b2_gain", -2.0f }, { mEq, "b3_freq", 4200.0f }, { mEq, "b3_gain", 2.0f }, { mEq, "b4_gain", 2.5f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 0.0f } }, qmix::flavourClean },
        { "Voix \xc2\xb7 Rock", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 5.0f }, { mPre, "hpf", 100.0f }, { mPre, "high", 1.0f },
            { mComp, "peak", 65.0f }, { mComp, "gain", 56.0f }, { mComp, "hpf", 150.0f }, { mComp, "hf", 25.0f },
            { mEq, "b1_gain", -3.0f }, { mEq, "b2_freq", 400.0f }, { mEq, "b2_gain", -2.5f }, { mEq, "b2_q", 1.4f },
            { mEq, "b3_freq", 2800.0f }, { mEq, "b3_gain", 3.0f }, { mEq, "b4_gain", 1.5f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 1.0f } }, qmix::flavourVintage },
        { "Voix \xc2\xb7 Rap", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 4.0f }, { mPre, "hpf", 80.0f }, { mPre, "low", 1.0f },
            { mComp, "peak", 55.0f }, { mComp, "gain", 58.0f }, { mComp, "hpf", 100.0f },
            { mEq, "b1_freq", 120.0f }, { mEq, "b1_gain", 1.0f }, { mEq, "b2_freq", 300.0f }, { mEq, "b2_gain", -3.0f },
            { mEq, "b3_freq", 5000.0f }, { mEq, "b3_gain", 2.5f }, { mEq, "b4_freq", 12000.0f }, { mEq, "b4_gain", 2.0f },
            { mLim, "gain", 4.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 1.0f }, { mLim, "transient", 20.0f } }, qmix::flavourCrisp },
        { "Voix \xc2\xb7 Choeurs", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 2.0f }, { mPre, "hpf", 150.0f }, { mPre, "high", 1.0f },
            { mComp, "peak", 50.0f }, { mComp, "gain", 51.0f }, { mComp, "hpf", 150.0f },
            { mEq, "b1_freq", 120.0f }, { mEq, "b1_gain", -4.0f }, { mEq, "b2_freq", 350.0f }, { mEq, "b2_gain", -2.0f },
            { mEq, "b3_freq", 3000.0f }, { mEq, "b3_gain", -1.5f }, { mEq, "b4_freq", 11000.0f }, { mEq, "b4_gain", 3.0f },
            { mLim, "power", 0.0f } }, qmix::flavourClean },
        { "Voix \xc2\xb7 Podcast", {
            { mPre, "model", (float) pm::digital }, { mPre, "input", 2.0f }, { mPre, "hpf", 80.0f },
            { mComp, "peak", 60.0f }, { mComp, "gain", 55.0f }, { mComp, "hpf", 100.0f },
            { mEq, "b1_freq", 100.0f }, { mEq, "b1_gain", -2.0f }, { mEq, "b2_freq", 280.0f }, { mEq, "b2_gain", -2.0f },
            { mEq, "b3_freq", 3500.0f }, { mEq, "b3_gain", 2.0f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 6.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 5.0f }, { mLim, "release", 200.0f } }, qmix::flavourClean },

        // ---------------------------------------------------------------- batterie
        { "Batterie \xc2\xb7 Kick", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 5.0f }, { mPre, "low", 2.0f }, { mPre, "hpf", 30.0f },
            { mComp, "peak", 45.0f }, { mComp, "gain", 50.0f }, { mComp, "limit", 1.0f },
            { mEq, "b1_freq", 60.0f }, { mEq, "b1_gain", 3.0f }, { mEq, "b2_freq", 350.0f }, { mEq, "b2_gain", -5.0f }, { mEq, "b2_q", 1.6f },
            { mEq, "b3_freq", 4000.0f }, { mEq, "b3_gain", 3.0f }, { mEq, "b3_q", 1.4f }, { mEq, "b4_gain", -2.0f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 1.0f }, { mLim, "transient", 40.0f } }, qmix::flavourCrisp },
        { "Batterie \xc2\xb7 Caisse claire", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 6.0f }, { mPre, "hpf", 80.0f },
            { mComp, "peak", 50.0f }, { mComp, "gain", 52.0f }, { mComp, "mix", 70.0f },
            { mEq, "b1_freq", 200.0f }, { mEq, "b1_type", (float) qmix::bell }, { mEq, "b1_gain", 2.5f }, { mEq, "b1_q", 1.2f },
            { mEq, "b2_freq", 500.0f }, { mEq, "b2_gain", -3.0f }, { mEq, "b3_freq", 5000.0f }, { mEq, "b3_gain", 2.5f }, { mEq, "b4_gain", 2.0f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 1.0f }, { mLim, "transient", 30.0f } }, qmix::flavourVintage },
        { "Batterie \xc2\xb7 Overheads", {
            { mPre, "model", (float) pm::transistor }, { mPre, "input", 2.0f }, { mPre, "hpf", 120.0f },
            { mComp, "peak", 30.0f }, { mComp, "gain", 47.0f }, { mComp, "hpf", 200.0f },
            { mEq, "b1_gain", -3.0f }, { mEq, "b2_freq", 450.0f }, { mEq, "b2_gain", -2.0f }, { mEq, "b3_freq", 2500.0f }, { mEq, "b3_gain", -1.0f },
            { mEq, "b4_freq", 12000.0f }, { mEq, "b4_gain", 2.5f },
            { mLim, "power", 0.0f } }, qmix::flavourClean },
        { "Batterie \xc2\xb7 Bus punchy", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 5.0f }, { mPre, "high", 1.0f }, { mPre, "bus", 1.0f },
            { mComp, "peak", 60.0f }, { mComp, "gain", 54.0f }, { mComp, "hpf", 150.0f }, { mComp, "mix", 60.0f },
            { mEq, "b1_gain", 1.0f }, { mEq, "b2_freq", 380.0f }, { mEq, "b2_gain", -3.0f }, { mEq, "b3_freq", 5000.0f }, { mEq, "b3_gain", 2.0f }, { mEq, "b4_gain", 1.5f },
            { mLim, "gain", 4.0f }, { mLim, "ceiling", -0.5f }, { mLim, "style", 1.0f } }, qmix::flavourCrisp },
        { "Batterie \xc2\xb7 Parall\xc3\xa8le \xc3\xa9" "cras\xc3\xa9" "e", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 12.0f }, { mPre, "bus", 1.0f }, { mPre, "mix", 70.0f },
            { mComp, "peak", 85.0f }, { mComp, "gain", 62.0f }, { mComp, "limit", 1.0f }, { mComp, "hpf", 80.0f }, { mComp, "mix", 40.0f },
            { mEq, "b1_gain", 2.0f }, { mEq, "b2_gain", -2.0f }, { mEq, "b4_gain", 2.0f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -0.5f }, { mLim, "style", 7.0f }, { mLim, "clip", 20.0f } }, qmix::flavourVintage },

        // ---------------------------------------------------------------- basse
        { "Basse \xc2\xb7 Ronde", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 7.0f }, { mPre, "low", 2.0f }, { mPre, "hpf", 30.0f },
            { mComp, "peak", 50.0f }, { mComp, "gain", 50.0f },
            { mEq, "b1_freq", 80.0f }, { mEq, "b1_gain", 1.5f }, { mEq, "b2_freq", 400.0f }, { mEq, "b2_gain", -2.5f }, { mEq, "b3_freq", 1800.0f }, { mEq, "b3_gain", 1.5f }, { mEq, "b4_gain", -2.0f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 4.0f } }, qmix::flavourVintage },
        { "Basse \xc2\xb7 Metal (accordage grave)", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 6.0f }, { mPre, "hpf", 35.0f },
            { mComp, "peak", 55.0f }, { mComp, "gain", 56.0f },
            { mEq, "b1_freq", 70.0f }, { mEq, "b1_gain", 2.0f }, { mEq, "b2_freq", 250.0f }, { mEq, "b2_gain", -3.5f }, { mEq, "b2_q", 1.3f },
            { mEq, "b3_freq", 1200.0f }, { mEq, "b3_gain", 3.0f }, { mEq, "b3_q", 1.2f }, { mEq, "b4_freq", 5000.0f }, { mEq, "b4_gain", -3.0f },
            { mLim, "gain", 4.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 4.0f } }, qmix::flavourCrisp },

        // ---------------------------------------------------------------- guitares
        { "Guitare \xc2\xb7 \xc3\x89lectrique rythmique", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 3.0f }, { mPre, "hpf", 80.0f },
            { mComp, "peak", 35.0f }, { mComp, "gain", 48.0f }, { mComp, "hpf", 150.0f },
            { mEq, "b1_type", (float) qmix::lowCut }, { mEq, "b1_freq", 80.0f }, { mEq, "b2_freq", 300.0f }, { mEq, "b2_gain", -2.5f },
            { mEq, "b3_freq", 2500.0f }, { mEq, "b3_gain", 1.5f }, { mEq, "b4_type", (float) qmix::highCut }, { mEq, "b4_freq", 11000.0f },
            { mLim, "power", 0.0f } }, qmix::flavourVintage },
        { "Guitare \xc2\xb7 Metal 7 cordes", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 2.0f }, { mPre, "hpf", 70.0f },
            { mComp, "peak", 25.0f }, { mComp, "gain", 46.0f }, { mComp, "hpf", 200.0f },
            { mEq, "b1_type", (float) qmix::lowCut }, { mEq, "b1_freq", 70.0f }, { mEq, "b2_freq", 350.0f }, { mEq, "b2_gain", -3.5f }, { mEq, "b2_q", 1.4f },
            { mEq, "b3_freq", 2200.0f }, { mEq, "b3_gain", 2.0f }, { mEq, "b4_type", (float) qmix::highCut }, { mEq, "b4_freq", 9500.0f },
            { mLim, "power", 0.0f } }, qmix::flavourCrisp },
        { "Guitare \xc2\xb7 Lead", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 4.0f }, { mPre, "hpf", 100.0f },
            { mComp, "peak", 45.0f }, { mComp, "gain", 52.0f },
            { mEq, "b1_type", (float) qmix::lowCut }, { mEq, "b1_freq", 100.0f }, { mEq, "b2_freq", 500.0f }, { mEq, "b2_gain", -1.5f },
            { mEq, "b3_freq", 1800.0f }, { mEq, "b3_gain", 2.5f }, { mEq, "b4_gain", -1.5f },
            { mLim, "power", 0.0f } }, qmix::flavourVintage },
        { "Guitare \xc2\xb7 Acoustique", {
            { mPre, "model", (float) pm::transistor }, { mPre, "input", 2.0f }, { mPre, "hpf", 90.0f }, { mPre, "high", 1.5f },
            { mComp, "peak", 45.0f }, { mComp, "gain", 51.0f },
            { mEq, "b1_gain", -2.0f }, { mEq, "b2_freq", 220.0f }, { mEq, "b2_gain", -3.0f }, { mEq, "b3_freq", 3000.0f }, { mEq, "b3_gain", 1.0f },
            { mEq, "b4_freq", 12000.0f }, { mEq, "b4_gain", 2.5f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 0.0f } }, qmix::flavourClean },

        // ---------------------------------------------------------------- claviers
        { "Claviers \xc2\xb7 Piano", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 2.0f }, { mPre, "hpf", 40.0f },
            { mComp, "peak", 35.0f }, { mComp, "gain", 48.0f },
            { mEq, "b1_gain", -1.0f }, { mEq, "b2_freq", 300.0f }, { mEq, "b2_gain", -2.0f }, { mEq, "b3_freq", 2500.0f }, { mEq, "b3_gain", 1.0f }, { mEq, "b4_gain", 1.5f },
            { mLim, "gain", 1.5f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 0.0f } }, qmix::flavourVintage },
        { "Claviers \xc2\xb7 Synth\xc3\xa9s et nappes", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 4.0f }, { mPre, "hpf", 60.0f },
            { mComp, "peak", 40.0f }, { mComp, "gain", 50.0f }, { mComp, "mix", 70.0f },
            { mEq, "b1_gain", -2.0f }, { mEq, "b2_freq", 400.0f }, { mEq, "b2_gain", -1.5f }, { mEq, "b4_freq", 10000.0f }, { mEq, "b4_gain", 2.0f },
            { mLim, "power", 0.0f } }, qmix::flavourClean },

        // ---------------------------------------------------------------- bus et master
        { "Bus \xc2\xb7 Instruments", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 3.0f }, { mPre, "bus", 1.0f },
            { mComp, "peak", 30.0f }, { mComp, "gain", 46.0f }, { mComp, "hpf", 120.0f },
            { mEq, "b2_freq", 300.0f }, { mEq, "b2_gain", -1.0f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -0.5f }, { mLim, "style", 4.0f } }, qmix::flavourVintage },
        { "Master \xc2\xb7 Rock moderne", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 6.0f }, { mPre, "low", 1.5f }, { mPre, "high", -1.0f }, { mPre, "hpf", 40.0f }, { mPre, "bus", 1.0f },
            { mComp, "peak", 42.0f }, { mComp, "gain", 48.0f }, { mComp, "hpf", 90.0f },
            { mEq, "b1_gain", -0.5f }, { mEq, "b2_gain", -1.5f }, { mEq, "b3_gain", 2.5f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 5.5f }, { mLim, "ceiling", -0.3f }, { mLim, "style", 1.0f }, { mLim, "release", 120.0f } }, qmix::flavourCrisp },
        { "Master \xc2\xb7 Doux", {
            { mPre, "model", (float) pm::vintage }, { mPre, "input", 2.0f }, { mPre, "bus", 1.0f },
            { mComp, "peak", 30.0f }, { mComp, "gain", 45.0f }, { mComp, "hpf", 100.0f },
            { mEq, "b1_gain", 0.5f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 6.0f } }, qmix::flavourVintage },
        { "Master \xc2\xb7 Streaming -14 LUFS", {
            { mPre, "model", (float) pm::digital }, { mPre, "input", 1.0f }, { mPre, "bus", 1.0f }, { mPre, "hpf", 25.0f },
            { mComp, "peak", 25.0f }, { mComp, "gain", 45.0f }, { mComp, "hpf", 120.0f },
            { mEq, "b1_freq", 40.0f }, { mEq, "b1_gain", 0.5f }, { mEq, "b4_freq", 12000.0f }, { mEq, "b4_gain", 1.0f },
            { mLim, "gain", 4.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 0.0f }, { mLim, "lookahead", 3.0f } }, qmix::flavourClean },
        { "Master \xc2\xb7 Club fort", {
            { mPre, "model", (float) pm::crisp }, { mPre, "input", 4.0f }, { mPre, "bus", 1.0f }, { mPre, "low", 1.0f },
            { mComp, "peak", 45.0f }, { mComp, "gain", 50.0f }, { mComp, "hpf", 80.0f },
            { mEq, "b1_freq", 55.0f }, { mEq, "b1_gain", 1.5f }, { mEq, "b2_freq", 300.0f }, { mEq, "b2_gain", -1.0f }, { mEq, "b4_gain", 1.5f },
            { mLim, "gain", 9.0f }, { mLim, "ceiling", -0.3f }, { mLim, "style", 3.0f }, { mLim, "clip", 30.0f } }, qmix::flavourCrisp },
        { "Master \xc2\xb7 Transparent", {
            { mPre, "power", 0.0f }, { mComp, "power", 0.0f },
            { mLim, "gain", 3.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 0.0f }, { mLim, "lookahead", 3.0f } }, qmix::flavourClean },

        // ---------------------------------------------------------------- créatif
        { "Cr\xc3\xa9" "atif \xc2\xb7 Lo-fi chaleureux", {
            { mPre, "model", (float) pm::tube }, { mPre, "input", 14.0f }, { mPre, "low", 2.0f }, { mPre, "high", -6.0f },
            { mComp, "peak", 70.0f }, { mComp, "gain", 58.0f },
            { mEq, "b1_type", (float) qmix::lowCut }, { mEq, "b1_freq", 120.0f }, { mEq, "b2_freq", 900.0f }, { mEq, "b2_gain", 3.0f },
            { mEq, "b4_type", (float) qmix::highCut }, { mEq, "b4_freq", 5500.0f },
            { mLim, "gain", 2.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 4.0f } }, qmix::flavourVintage },
        { "Cr\xc3\xa9" "atif \xc2\xb7 Radio / t\xc3\xa9l\xc3\xa9phone", {
            { mPre, "model", (float) pm::opamp }, { mPre, "input", 10.0f },
            { mComp, "peak", 60.0f }, { mComp, "gain", 62.0f },
            { mEq, "b1_type", (float) qmix::lowCut }, { mEq, "b1_freq", 400.0f }, { mEq, "b3_freq", 1800.0f }, { mEq, "b3_gain", 5.0f }, { mEq, "b3_q", 1.2f },
            { mEq, "b4_type", (float) qmix::highCut }, { mEq, "b4_freq", 3500.0f },
            { mLim, "gain", 4.0f }, { mLim, "ceiling", -1.0f }, { mLim, "style", 7.0f } }, qmix::flavourClean },
    };
    return p;
}

int NineProcessor::getNumPrograms() { return (int) factoryPresets().size(); }
const String NineProcessor::getProgramName (int i)
{
    return isPositiveAndBelow (i, getNumPrograms()) ? String::fromUTF8 (factoryPresets()[(size_t) i].name) : String();
}
void NineProcessor::setCurrentProgram (int i) { if (isPositiveAndBelow (i, getNumPrograms())) runMuted ([this, i] { loadFactoryPreset (i); }); }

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
    const auto ord = getOrder();
    for (int i = 0; i < kMods; ++i) o << ord[(size_t) i] << (i < kMods - 1 ? "," : "");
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
        uiSizeIdx = -1;   // NINEHANDS_SIZE_SESSION : la fenetre rouvre a la taille par defaut du plugin (taille de l'instance gardee pendant la session seulement)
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
    if (abState[slot].isValid()) { auto t = abState[slot]; runMuted ([this, t] { loadTree (t, false); }); }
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
    runMuted ([this, t] { loadTree (t, false); });
    presetDirty = true;
    return true;
}

bool NineProcessor::redo()
{
    if (redoStack.empty()) return false;
    undoStack.push_back (saveTree (false));
    auto t = redoStack.back(); redoStack.pop_back();
    runMuted ([this, t] { loadTree (t, false); });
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
