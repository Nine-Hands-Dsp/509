#include "PluginProcessor.h"
// 509 : moteur seul, sans fenêtre

using namespace juce;

static NormalisableRange<float> logRange (float lo, float hi)
{
    return { lo, hi, [] (float a, float b, float v) { return a * std::pow (b / a, v); },
                     [] (float a, float b, float v) { return std::log (v / a) / std::log (b / a); }, nullptr };
}

static String hzText (float v, int)
{
    if (v >= 1000.0f) return String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz";
    return String ((int) std::round (v)) + " Hz";
}

AudioProcessorValueTreeState::ParameterLayout PreMixProcessor::createLayout()
{
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pct = [] (float v, int) { return String ((int) std::round (v)) + " %"; };
    auto db  = [] (float v, int) { return (v > 0.04f ? "+" : "") + String (std::abs (v) < 0.05f ? 0.0f : v, 1) + " dB"; };
    auto onOff = [] (bool v, int) { return v ? String ("On") : String ("Off"); };
    auto add = [&] (std::unique_ptr<RangedAudioParameter> p) { l.add (std::move (p)); };
    using F = AudioParameterFloat; using B = AudioParameterBool; using A = AudioParameterFloatAttributes;

    add (std::make_unique<B> (ParameterID { "power", 1 }, "Power", true, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    add (std::make_unique<F> (ParameterID { "input", 1 }, "Input", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
    add (std::make_unique<F> (ParameterID { "output", 1 }, "Output", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
    add (std::make_unique<AudioParameterChoice> (ParameterID { "model", 1 }, "Console",
                                                 StringArray { "Tube", "Transistor", "Op-Amp", "Neve VR Legend", "SSL 4000 G", "Digital" }, pm::neve));
    add (std::make_unique<B> (ParameterID { "bus", 1 }, "Bus Mode", false,
                              AudioParameterBoolAttributes().withStringFromValueFunction ([] (bool v, int) { return v ? String ("Bus") : String ("Track"); })));
    add (std::make_unique<B> (ParameterID { "xfmr", 1 }, "Transformer", true, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    add (std::make_unique<F> (ParameterID { "hpf", 1 }, "HPF", logRange (20.0f, 400.0f), 20.0f,
                              A().withStringFromValueFunction ([] (float v, int) { return v <= 20.5f ? String ("Off") : hzText (v, 0); })));
    add (std::make_unique<F> (ParameterID { "low", 1 }, "Low", NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
    add (std::make_unique<F> (ParameterID { "high", 1 }, "High", NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
    add (std::make_unique<F> (ParameterID { "mix", 1 }, "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.01f), 100.0f, A().withStringFromValueFunction (pct)));
    add (std::make_unique<B> (ParameterID { "os", 1 }, "Oversampling 4x", true, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    add (std::make_unique<B> (ParameterID { "autogain", 1 }, "Auto Gain", false, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    return l;
}

//==============================================================================
PreMixProcessor::PreMixProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PREMIX", createLayout())
{
    pPower = apvts.getRawParameterValue ("power");
    pIn    = apvts.getRawParameterValue ("input");
    pOut   = apvts.getRawParameterValue ("output");
    pModel = apvts.getRawParameterValue ("model");
    pBus   = apvts.getRawParameterValue ("bus");
    pXfmr  = apvts.getRawParameterValue ("xfmr");
    pHpf   = apvts.getRawParameterValue ("hpf");
    pLow   = apvts.getRawParameterValue ("low");
    pHigh  = apvts.getRawParameterValue ("high");
    pMix   = apvts.getRawParameterValue ("mix");
    pOs    = apvts.getRawParameterValue ("os");
    pAuto  = apvts.getRawParameterValue ("autogain");
    for (int i = 0; i < 128; ++i) { ccMap[i] = -1; ccMin[i] = 127; ccMax[i] = 0; }
    for (int i = 0; i < kMaxParams; ++i) { pendingValue[i] = 0.0f; pendingSet[i] = false; }
    jassert (getParameters().size() <= kMaxParams);
    startTimerHz (60);
}

PreMixProcessor::~PreMixProcessor() { stopTimer(); }

bool PreMixProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    if (in != out) return false;
    return out == AudioChannelSet::mono() || out == AudioChannelSet::stereo();
}

void PreMixProcessor::configureStrip (pm::Strip& s, int model, bool bus, bool xfmr, bool osOn)
{
    const bool useOs = osOn && osFactor > 1;
    s.configure (model, bus, xfmr, sr * (useOs ? (double) osFactor : 1.0), ! useOs);   // sans suréchantillonnage : ADAA
    s.setControls (sHpf, sLow, sHigh);
}

// Filtres demi-bande RIF à phase linéaire, choisis pour que la latence totale tombe sur un nombre
// ENTIER d'échantillons : le chemin sec (MIX, POWER) et la compensation du DAW restent exactement en
// phase, sans passe-tout de retard fractionnaire. Bande passante plate jusqu'à ~20 kHz à 44,1 kHz,
// réjection >= 75 dB au retour (le repliement mesuré reste sous -74 dB même à INPUT +24).
std::unique_ptr<dsp::Oversampling<float>> PreMixProcessor::makeOversampler (int stages, int block)
{
    using O = dsp::Oversampling<float>;
    if (stages <= 0) return nullptr;
    const float firstUp[]   = { 0.05f, 0.045f, 0.055f, 0.04f };
    const float firstDown[] = { 0.05f, 0.055f, 0.045f, 0.06f, 0.04f };
    for (float tu : firstUp)
        for (float td : firstDown)
        {
            auto o = std::make_unique<O> (2);
            o->addOversamplingStage (O::filterHalfBandFIREquiripple, tu, -90.0f, td, -75.0f);
            if (stages > 1) o->addOversamplingStage (O::filterHalfBandFIREquiripple, 0.10f, -100.0f, 0.12f, -85.0f);
            o->initProcessing ((size_t) block);
            const double L = o->getLatencyInSamples();
            if (std::abs (L - std::round (L)) < 1.0e-6) return o;
        }
    auto o = std::make_unique<O> (2, stages, O::filterHalfBandFIREquiripple, true, true);
    o->setUsingIntegerLatency (true);
    o->initProcessing ((size_t) block);
    return o;
}

void PreMixProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    currentRate = sampleRate;
    maxBlock = jmax (64, samplesPerBlock);

    // suréchantillonnage : la console tourne vers 176-192 kHz quelle que soit la fréquence du projet
    // (4x à 44,1 / 48 kHz, 2x à 88,2 / 96 kHz, rien au-delà)
    const int stages = sampleRate < 66000.0 ? 2 : (sampleRate < 132000.0 ? 1 : 0);
    osFactor = 1 << stages;
    osFactorShown = osFactor;
    os = makeOversampler (stages, maxBlock);
    osLatency = os != nullptr ? (int) std::lround (os->getLatencyInSamples()) : 0;

    dryDelay.setSize (2, osLatency + maxBlock + 16); dryDelay.clear(); dryPos = 0;
    dryBuf.setSize (2, maxBlock);
    wetBuf.setSize (2, maxBlock);

    sIn = Decibels::decibelsToGain ((double) pIn->load());
    sOut = Decibels::decibelsToGain ((double) pOut->load());
    sMix = pMix->load() * 0.01;
    sPower = pPower->load() > 0.5f ? 1.0 : 0.0;
    sHpf = pHpf->load(); sLow = pLow->load(); sHigh = pHigh->load();

    cfgModel = (int) pModel->load(); cfgBus = pBus->load() > 0.5f ? 1 : 0; cfgXfmr = pXfmr->load() > 0.5f ? 1 : 0; cfgOs = pOs->load() > 0.5f ? 1 : 0;
    active = 0; xfadeLeft = 0;
    configureStrip (strip[0], cfgModel, cfgBus == 1, cfgXfmr == 1, cfgOs == 1);
    configureStrip (strip[1], cfgModel, cfgBus == 1, cfgXfmr == 1, cfgOs == 1);
    activeLatency = cfgOs == 1 ? osLatency : 0;
    setLatencySamples (activeLatency);
    fadeIn = 0;
}

//==============================================================================
void PreMixProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    ScopedNoDenormals noDenormals;
    const int numCh = jmin (2, buffer.getNumChannels());
    const int n = buffer.getNumSamples();
    for (int c = numCh; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);
    if (n == 0 || numCh == 0) return;
    if (n > maxBlock)                                         // bloc plus grand qu'annoncé : découpé, jamais d'allocation
    {
        for (int s0 = 0; s0 < n; s0 += maxBlock)
        {
            AudioBuffer<float> part (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), s0, jmin (maxBlock, n - s0));
            processBlock (part, midi);
        }
        return;
    }

    //-------------------------------------------------------------- MIDI : Learn + CC appris (file vers le thread de messages)
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (! m.isController()) continue;
        const int cc = m.getControllerNumber(), v = m.getControllerValue();
        const int lp = learnParam.load();
        if (lp >= 0)
        {
            for (auto& x : ccMap) if (x.load() == lp) x = -1;
            ccMap[cc] = lp; learnParam = -1; lastLearnedCc = cc;
            ccMin[cc] = v; ccMax[cc] = v;
        }
        const int pi = ccMap[cc].load();
        if (pi < 0 || pi >= kMaxParams) continue;
        if (v < ccMin[cc].load()) ccMin[cc] = v;
        if (v > ccMax[cc].load()) ccMax[cc] = v;
        const int lo = ccMin[cc].load(), hi = ccMax[cc].load();
        float x = (float) v / 127.0f;
        if (hi - lo >= 64) x = jlimit (0.0f, 1.0f, ((float) (v - lo) - 1.0f) / jmax (1.0f, (float) (hi - lo) - 2.0f));
        pendingValue[pi] = x;
        pendingSet[pi] = true;
    }

    //-------------------------------------------------------------- configuration : suréchantillonnage, console, BUS, XFMR
    const int model = jlimit (0, pm::numModels - 1, (int) pModel->load());
    const int bus = pBus->load() > 0.5f ? 1 : 0, xf = pXfmr->load() > 0.5f ? 1 : 0, osOn = pOs->load() > 0.5f ? 1 : 0;
    if (osOn != cfgOs)
    {
        // changement de latence : les deux tranches repartent à la nouvelle fréquence, court fondu d'entrée
        cfgOs = osOn; cfgModel = model; cfgBus = bus; cfgXfmr = xf;
        configureStrip (strip[0], model, bus == 1, xf == 1, osOn == 1);
        configureStrip (strip[1], model, bus == 1, xf == 1, osOn == 1);
        active = 0; xfadeLeft = 0;
        activeLatency = osOn == 1 ? osLatency : 0;
        dryDelay.clear();
        if (os != nullptr) os->reset();
        fadeIn = (int) (0.03 * sr);
    }
    else if (model != cfgModel || bus != cfgBus || xf != cfgXfmr)
    {
        // nouvelle configuration dans l'autre tranche, fondu enchaîné de 25 ms (aucun clic)
        cfgModel = model; cfgBus = bus; cfgXfmr = xf;
        active ^= 1;
        configureStrip (strip[active], model, bus == 1, xf == 1, osOn == 1);
        const double rate = sr * (osOn == 1 ? (double) osFactor : 1.0);
        xfadeLen = jmax (1, (int) (0.025 * rate));
        xfadeLeft = xfadeLen;
    }

    float* out[2] = { buffer.getWritePointer (0), buffer.getWritePointer (numCh > 1 ? 1 : 0) };
    const float* inR = buffer.getReadPointer (numCh > 1 ? 1 : 0);
    for (int i = 0; i < n; ++i) { dryBuf.setSample (0, i, out[0][i]); dryBuf.setSample (1, i, inR[i]); }

    //-------------------------------------------------------------- INPUT (lissé 20 ms)
    const double aS = 1.0 - std::exp (-1.0 / (0.02 * sr));
    const double inT = Decibels::decibelsToGain ((double) pIn->load());
    double inSum = 0.0, peak = 0.0;
    for (int i = 0; i < n; ++i)
    {
        sIn += (inT - sIn) * aS;
        for (int ch = 0; ch < 2; ++ch)
        {
            const double v = dryBuf.getSample (ch, i) * sIn;
            wetBuf.setSample (ch, i, (float) v);
            inSum += 0.5 * v * v;
            peak = jmax (peak, std::abs (v));
        }
    }
    inRms = (float) std::sqrt (inSum / n);
    {
        const auto& S = pm::spec (model);
        const double hr = S.shaper == pm::Shaper::linear ? 1.0 : S.H;
        const double over = Decibels::gainToDecibels (peak / hr, -100.0);    // dB sous la marge de la console
        heat = (float) jlimit (0.0, 1.0, (over + 14.0) / 14.0);
    }

    //-------------------------------------------------------------- HPF / LOW / HIGH : lissés par bloc
    {
        const double aB = 1.0 - std::exp (-(double) n / (0.03 * sr));
        const float tH = pHpf->load(), tL = pLow->load(), tHi = pHigh->load();
        sHpf  = std::abs (tH - sHpf) < 0.05f ? tH : (float) (sHpf * std::pow ((double) tH / sHpf, aB));   // en log : glisse naturellement
        sLow  += (float) ((tL - sLow) * aB);  if (std::abs (tL - sLow) < 0.003f) sLow = tL;
        sHigh += (float) ((tHi - sHigh) * aB); if (std::abs (tHi - sHigh) < 0.003f) sHigh = tHi;
        strip[active].setControls (sHpf, sLow, sHigh);
        if (xfadeLeft > 0) strip[active ^ 1].setControls (sHpf, sLow, sHigh);
    }

    //-------------------------------------------------------------- la console (suréchantillonnée 4x si demandé)
    auto runStrip = [this] (float* d0, float* d1, int len)
    {
        auto& A = strip[active];
        auto& Bs = strip[active ^ 1];
        for (int j = 0; j < len; ++j)
        {
            double l = d0[j], r = d1[j];
            if (xfadeLeft > 0)
            {
                double l2 = l, r2 = r;
                A.process (l, r);
                Bs.process (l2, r2);
                const double g = 1.0 - (double) xfadeLeft / (double) xfadeLen;
                l = l * g + l2 * (1.0 - g);
                r = r * g + r2 * (1.0 - g);
                --xfadeLeft;
            }
            else A.process (l, r);
            d0[j] = (float) l; d1[j] = (float) r;
        }
    };
    if (osOn == 1 && os != nullptr && osFactor > 1)
    {
        dsp::AudioBlock<float> blk (wetBuf.getArrayOfWritePointers(), 2, (size_t) n);
        auto up = os->processSamplesUp (blk);
        runStrip (up.getChannelPointer (0), up.getChannelPointer (1), (int) up.getNumSamples());
        os->processSamplesDown (blk);
    }
    else
        runStrip (wetBuf.getWritePointer (0), wetBuf.getWritePointer (1), n);

    //-------------------------------------------------------------- MIX (parallèle, sans décalage), OUTPUT (+ AUTO GAIN), POWER
    const bool autoGain = pAuto->load() > 0.5f;
    const double mixT = pMix->load() * 0.01, powT = pPower->load() > 0.5f ? 1.0 : 0.0;
    const double outT = Decibels::decibelsToGain ((double) pOut->load() - (autoGain ? (double) pIn->load() : 0.0));
    const int D = dryDelay.getNumSamples();
    double outSum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        sMix += (mixT - sMix) * aS; sOut += (outT - sOut) * aS; sPower += (powT - sPower) * aS;
        float fade = 1.0f;
        if (fadeIn > 0) { fade = 1.0f - (float) fadeIn / (float) (0.03 * sr); --fadeIn; }
        for (int ch = 0; ch < 2; ++ch)
        {
            dryDelay.setSample (ch, dryPos, dryBuf.getSample (ch, i));
            const double dry = dryDelay.getSample (ch, (dryPos - activeLatency + D) % D);
            const double wet = wetBuf.getSample (ch, i);
            // le MIX garde le niveau du sec à l'entrée de la console : le sec suit INPUT (pas de trou de niveau)
            const double m = (dry * sIn * (1.0 - sMix) + wet * sMix) * sOut;
            const double o = (dry * (1.0 - sPower) + m * sPower) * fade;
            if (ch < numCh) out[ch][i] = (float) o;
            outSum += 0.5 * o * o;
        }
        dryPos = (dryPos + 1) % D;
    }
    outRms = (float) std::sqrt (outSum / n);
}

//==============================================================================
void PreMixProcessor::timerCallback()
{
    auto& params = getParameters();
    for (int i = 0; i < params.size() && i < kMaxParams; ++i)
        if (pendingSet[i].exchange (false))
        {
            auto* p = params[i];
            p->beginChangeGesture();
            p->setValueNotifyingHost (pendingValue[i].load());
            p->endChangeGesture();
        }
    // latence annoncée à l'hôte (thread de messages)
    const int lat = pOs->load() > 0.5f ? osLatency : 0;
    if (lat != getLatencySamples()) setLatencySamples (lat);
}

int PreMixProcessor::paramIndexOf (const String& id) const
{
    auto& params = getParameters();
    for (int i = 0; i < params.size(); ++i)
        if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (params[i]))
            if (wp->paramID == id) return i;
    return -1;
}

int PreMixProcessor::ccForParam (int pi) const
{
    for (int c = 0; c < 128; ++c) if (ccMap[c].load() == pi) return c;
    return -1;
}

void PreMixProcessor::clearMidiFor (int pi)
{
    for (auto& x : ccMap) if (x.load() == pi) x = -1;
    if (learnParam.load() == pi) learnParam = -1;
}

void PreMixProcessor::setParam (const String& id, float realValue)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (realValue));
        p->endChangeGesture();
    }
}

//==============================================================================
const std::vector<PreMixProcessor::FactoryPreset>& PreMixProcessor::factoryPresets()
{
    // model : 0 Tube, 1 Transistor, 2 Op-Amp, 3 Neve VR Legend, 4 SSL 4000 G, 5 Digital
    static const std::vector<FactoryPreset> p = {
        { "Default",              {} },
        { "Neve Vocal Warmth",    { { "model", 3 }, { "input", 6 }, { "output", -5 }, { "hpf", 80 }, { "high", 1.5f } } },
        { "Neve Bass Iron",       { { "model", 3 }, { "input", 10 }, { "output", -8 }, { "low", 2 } } },
        { "Neve Mix Bus",         { { "model", 3 }, { "bus", 1 }, { "input", 3 }, { "output", -3 }, { "high", 1 } } },
        { "Neve Drums Drive",     { { "model", 3 }, { "input", 14 }, { "output", -11 }, { "mix", 70 } } },
        { "SSL Drum Bus",         { { "model", 4 }, { "bus", 1 }, { "input", 8 }, { "output", -7 }, { "low", 1.5f }, { "high", 2 } } },
        { "SSL Mix Bus",          { { "model", 4 }, { "bus", 1 }, { "input", 3 }, { "output", -3 } } },
        { "SSL Snare Crunch",     { { "model", 4 }, { "input", 18 }, { "output", -12 }, { "hpf", 90 }, { "mix", 60 } } },
        { "SSL Vocal Air",        { { "model", 4 }, { "input", 4 }, { "output", -4 }, { "hpf", 100 }, { "high", 3 } } },
        { "Tube Glow",            { { "model", 0 }, { "input", 8 }, { "output", -7 } } },
        { "Tube Guitar Bus",      { { "model", 0 }, { "bus", 1 }, { "input", 12 }, { "output", -9 }, { "hpf", 70 } } },
        { "Transistor Punch",     { { "model", 1 }, { "input", 10 }, { "output", -8 }, { "low", 1 } } },
        { "Op-Amp Clean Bus",     { { "model", 2 }, { "bus", 1 }, { "input", 2 }, { "output", -2 } } },
        { "Digital Clean",        { { "model", 5 }, { "xfmr", 0 } } },
        { "Digital + Iron",       { { "model", 5 }, { "xfmr", 1 }, { "input", 6 }, { "output", -6 } } },
    };
    return p;
}

int PreMixProcessor::getNumPrograms() { return (int) factoryPresets().size(); }
const String PreMixProcessor::getProgramName (int i) { return isPositiveAndBelow (i, (int) factoryPresets().size()) ? String (factoryPresets()[(size_t) i].name) : String(); }
void PreMixProcessor::setCurrentProgram (int i) { if (isPositiveAndBelow (i, getNumPrograms())) loadFactoryPreset (i); }

void PreMixProcessor::loadFactoryPreset (int index)
{
    const auto& fp = factoryPresets()[(size_t) jlimit (0, (int) factoryPresets().size() - 1, index)];
    for (auto* p : getParameters())
        if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (p))
            if (wp->paramID != "power" && wp->paramID != "os")
            {
                p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture();
            }
    for (const auto& v : fp.values) setParam (v.first, v.second);
    currentPreset = index;
    presetName = fp.name;
    presetDirty = false;
}

ValueTree PreMixProcessor::savePresetTree() const
{
    ValueTree t ("PREMIXPRESET");
    for (auto* p : getParameters())
        if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (p))
            if (wp->paramID != "power")
                t.setProperty (wp->paramID, p->getValue(), nullptr);
    return t;
}

void PreMixProcessor::loadPresetTree (const ValueTree& t, const String& name)
{
    for (auto* p : getParameters())
        if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (p))
            if (t.hasProperty (wp->paramID))
                p->setValueNotifyingHost ((float) t[wp->paramID]);
    presetName = name;
    currentPreset = -1;
    presetDirty = false;
}

//==============================================================================
void PreMixProcessor::getStateInformation (MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("uiSize", uiSizeIdx.load(), nullptr);
    state.setProperty ("glow", glowIdx.load(), nullptr);
    state.setProperty ("meter", meterMode.load(), nullptr);
    state.setProperty ("preset", currentPreset.load(), nullptr);
    state.setProperty ("presetName", presetName, nullptr);
    state.setProperty ("presetDirty", presetDirty.load(), nullptr);
    String map;
    for (int c = 0; c < 128; ++c)
        if (ccMap[c].load() >= 0)
            if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (getParameters()[ccMap[c].load()]))
                map << c << "=" << wp->paramID << ";";
    state.setProperty ("midiMap", map, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void PreMixProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto t = ValueTree::fromXml (*xml);
        if (! t.isValid()) return;
        apvts.replaceState (t);
        uiSizeIdx     = (int) t.getProperty ("uiSize", -1);
        uiSizeIdx = -1;   // NINEHANDS_SIZE_SESSION : la fenetre rouvre a la taille par defaut du plugin (taille de l'instance gardee pendant la session seulement)
        glowIdx       = jlimit (0, 3, (int) t.getProperty ("glow", 3));
        meterMode     = jlimit (0, 1, (int) t.getProperty ("meter", 1));
        currentPreset = (int) t.getProperty ("preset", 0);
        presetName    = t.getProperty ("presetName", "Default").toString();
        presetDirty   = (bool) t.getProperty ("presetDirty", false);
        for (auto& x : ccMap) x = -1;
        for (auto& e : StringArray::fromTokens (t.getProperty ("midiMap").toString(), ";", ""))
        {
            const int c = e.upToFirstOccurrenceOf ("=", false, false).getIntValue();
            const int pi = paramIndexOf (e.fromFirstOccurrenceOf ("=", false, false));
            if (isPositiveAndBelow (c, 128) && pi >= 0) ccMap[c] = pi;
        }
    }
}

AudioProcessorEditor* PreMixProcessor::createEditor() { return nullptr; }
// 509 : createPluginFilter fourni par 509
