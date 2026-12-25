#include "PluginProcessor.h"
#include "../../Source/NineHandsText.h"
// 509 : moteur seul, sans fenêtre

using namespace juce;

static NormalisableRange<float> logRange (float lo, float hi)
{
    return { lo, hi, [] (float a, float b, float v) { return a * std::pow (b / a, v); },
                     [] (float a, float b, float v) { return std::log (v / a) / std::log (b / a); }, nullptr };
}

static float hzValue (const String& t) { return NineHandsText::hertz (t); }
static String hzText (float v, int)
{
    if (v >= 1000.0f) return String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz";
    return String ((int) std::round (v)) + " Hz";
}

AudioProcessorValueTreeState::ParameterLayout CompMixProcessor::createLayout()
{
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pct = [] (float v, int) { return String ((int) std::round (v)) + " %"; };
    auto db  = [] (float v, int) { return (v > 0.04f ? "+" : "") + String (v, 1) + " dB"; };
    auto onOff = [] (bool v, int) { return v ? String ("On") : String ("Off"); };
    auto add = [&] (std::unique_ptr<RangedAudioParameter> p) { l.add (std::move (p)); };
    using F = AudioParameterFloat; using B = AudioParameterBool; using A = AudioParameterFloatAttributes;

    add (std::make_unique<B> (ParameterID { "power", 1 }, "Power", true, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    add (std::make_unique<F> (ParameterID { "gain", 1 }, "Gain", NormalisableRange<float> (0.0f, 100.0f, 0.01f), 50.0f,
                              A().withStringFromValueFunction ([] (float v, int) { const double d = cm::gainDb (v); return String (v, 1) + "  (" + (d > 0.04 ? "+" : "") + String (d, 1) + " dB)"; })));
    add (std::make_unique<F> (ParameterID { "peak", 1 }, "Peak Reduction", NormalisableRange<float> (0.0f, 100.0f, 0.01f), 40.0f,
                              A().withStringFromValueFunction ([] (float v, int) { return String (v, 1); })));
    add (std::make_unique<B> (ParameterID { "limit", 1 }, "Limit", false,
                              AudioParameterBoolAttributes().withStringFromValueFunction ([] (bool v, int) { return v ? String ("Limit") : String ("Compress"); })));
    add (std::make_unique<F> (ParameterID { "hf", 1 }, "HF Emphasis", NormalisableRange<float> (0.0f, 100.0f, 0.01f), 0.0f, A().withStringFromValueFunction (pct)));
    add (std::make_unique<F> (ParameterID { "hpf", 1 }, "Sidechain HPF", logRange (20.0f, 500.0f), 20.0f,
                              A().withStringFromValueFunction ([] (float v, int) { return v <= 20.5f ? String ("Off") : hzText (v, 0); })));
    add (std::make_unique<F> (ParameterID { "mix", 1 }, "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.01f), 100.0f, A().withStringFromValueFunction (pct)));
    add (std::make_unique<F> (ParameterID { "output", 1 }, "Output", NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
    add (std::make_unique<B> (ParameterID { "os", 1 }, "Oversampling 4x", true, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    add (std::make_unique<B> (ParameterID { "multi", 1 }, "Multiband", false, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    add (std::make_unique<AudioParameterChoice> (ParameterID { "phase", 1 }, "Crossover Phase", StringArray { "Minimum", "Linear" }, 0));
    add (std::make_unique<F> (ParameterID { "xo1", 1 }, "Crossover 1", logRange (20.0f, 1000.0f),  140.0f, A().withStringFromValueFunction (hzText).withValueFromStringFunction (hzValue)));
    add (std::make_unique<F> (ParameterID { "xo2", 1 }, "Crossover 2", logRange (100.0f, 8000.0f), 900.0f, A().withStringFromValueFunction (hzText).withValueFromStringFunction (hzValue)));
    add (std::make_unique<F> (ParameterID { "xo3", 1 }, "Crossover 3", logRange (1000.0f, 16000.0f), 5200.0f, A().withStringFromValueFunction (hzText).withValueFromStringFunction (hzValue)));
    static const char* nm[kBands] = { "Low", "Low Mid", "High Mid", "High" };
    for (int b = 0; b < kBands; ++b)
    {
        const String p = String (nm[b]) + " ";
        add (std::make_unique<F> (ParameterID { bandId (b, "pr"), 1 }, p + "Peak Reduction", NormalisableRange<float> (-20.0f, 20.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
        add (std::make_unique<F> (ParameterID { bandId (b, "gain"), 1 }, p + "Gain", NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, A().withStringFromValueFunction (db)));
        add (std::make_unique<F> (ParameterID { bandId (b, "mix"), 1 }, p + "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.01f), 100.0f, A().withStringFromValueFunction (pct)));
        add (std::make_unique<B> (ParameterID { bandId (b, "limit"), 1 }, p + "Limit", false,
                                  AudioParameterBoolAttributes().withStringFromValueFunction ([] (bool v, int) { return v ? String ("Limit") : String ("Compress"); })));
        add (std::make_unique<B> (ParameterID { bandId (b, "solo"), 1 }, p + "Solo", false, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
        add (std::make_unique<B> (ParameterID { bandId (b, "bypass"), 1 }, p + "Bypass", false, AudioParameterBoolAttributes().withStringFromValueFunction (onOff)));
    }
    return l;
}

//==============================================================================
CompMixProcessor::CompMixProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "COMPMIX", createLayout())
{
    pPower = apvts.getRawParameterValue ("power");
    pGain  = apvts.getRawParameterValue ("gain");
    pPeak  = apvts.getRawParameterValue ("peak");
    pLimit = apvts.getRawParameterValue ("limit");
    pHf    = apvts.getRawParameterValue ("hf");
    pHpf   = apvts.getRawParameterValue ("hpf");
    pMix   = apvts.getRawParameterValue ("mix");
    pOut   = apvts.getRawParameterValue ("output");
    pOs    = apvts.getRawParameterValue ("os");
    pMulti = apvts.getRawParameterValue ("multi");
    pPhase = apvts.getRawParameterValue ("phase");
    pXo[0] = apvts.getRawParameterValue ("xo1");
    pXo[1] = apvts.getRawParameterValue ("xo2");
    pXo[2] = apvts.getRawParameterValue ("xo3");
    for (int b = 0; b < kBands; ++b)
    {
        band[b].pr     = apvts.getRawParameterValue (bandId (b, "pr"));
        band[b].gain   = apvts.getRawParameterValue (bandId (b, "gain"));
        band[b].mix    = apvts.getRawParameterValue (bandId (b, "mix"));
        band[b].limit  = apvts.getRawParameterValue (bandId (b, "limit"));
        band[b].solo   = apvts.getRawParameterValue (bandId (b, "solo"));
        band[b].bypass = apvts.getRawParameterValue (bandId (b, "bypass"));
        bandGrDb[b] = 0.0f;
    }
    for (auto& c : lpConv) c = std::make_unique<dsp::Convolution> (dsp::Convolution::NonUniform { 512 });
    for (int i = 0; i < 128; ++i) { ccMap[i] = -1; ccMin[i] = 127; ccMax[i] = 0; }
    for (int i = 0; i < kMaxParams; ++i) { pendingValue[i] = 0.0f; pendingSet[i] = false; }
    jassert (getParameters().size() <= kMaxParams);
    startTimerHz (60);
}

CompMixProcessor::~CompMixProcessor() { stopTimer(); }

bool CompMixProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    if (in != out) return false;
    return out == AudioChannelSet::mono() || out == AudioChannelSet::stereo();
}

std::array<float, 3> CompMixProcessor::crossovers() const
{
    std::array<float, 3> x { pXo[0]->load(), pXo[1]->load(), pXo[2]->load() };
    std::sort (x.begin(), x.end());
    x[1] = jmax (x[1], x[0] * 1.15f);
    x[2] = jmax (x[2], x[1] * 1.15f);
    return x;
}

int CompMixProcessor::latencyFor (bool multi, int phase, bool osOn) const
{
    return (multi && phase == 1 ? (firLen - 1) / 2 : 0) + (osOn ? osLatency : 0);
}

void CompMixProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    currentRate = sampleRate;
    maxBlock = jmax (64, samplesPerBlock);
    firLen = sr <= 50000.0 ? 4097 : sr <= 100000.0 ? 8193 : 16385;

    for (auto& c : cell) c.prepare (sr);
    single.prepare (sr);
    for (auto& g : cellGain) g = 1.0;
    singleGain = 1.0;
    for (auto& b : scHpf) for (auto& f : b) { f.setIdentity(); f.reset(); }
    for (auto& f : scHf) { f.setIdentity(); f.reset(); }
    lastHpf = lastHf = -1.0f;
    for (auto& x : xoMin) x.reset();
    apLow3.reset(); apHigh1.reset();
    designedXo = { 0, 0, 0 };

    os = std::make_unique<dsp::Oversampling<float>> (2, 2, dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
    os->initProcessing ((size_t) maxBlock * 2);
    osLatency = (int) std::round (os->getLatencyInSamples());
    tube1x.prepare (sr);
    tube4x.prepare (sr * 4.0);

    for (auto& c : lpConv) { c->prepare ({ sr, (uint32) (maxBlock * 2), 2 }); c->reset(); }
    for (auto& b : lpBuf) b.setSize (2, maxBlock * 2);
    for (auto& b : bandBuf) b.setSize (2, maxBlock * 2);
    xDelay.setSize (2, firLen + maxBlock * 2 + 8); xDelay.clear(); xDelayPos = 0;
    firXo = { -1, -1, -1 };
    designFir (crossovers());

    dryDelay.setSize (2, firLen + osLatency + maxBlock * 2 + 16); dryDelay.clear(); dryPos = 0;
    dryBuf.setSize (2, maxBlock * 2);
    wetBuf.setSize (2, maxBlock * 2);
    monoTmp.assign ((size_t) maxBlock * 2, 0.0f);

    sGain = Decibels::decibelsToGain (cm::gainDb (pGain->load()));
    sOut = Decibels::decibelsToGain ((double) pOut->load());
    sMix = pMix->load() * 0.01;
    sPower = pPower->load() > 0.5f ? 1.0 : 0.0;
    sPeak = cm::peakReductionGain (pPeak->load());
    for (int b = 0; b < kBands; ++b) { sBandMakeup[b] = 1; sBandMix[b] = 1; sBandPr[b] = 1; sBandOn[b] = 1; }

    lastMulti = pMulti->load() > 0.5f ? 1 : 0; lastPhase = (int) pPhase->load(); lastOs = pOs->load() > 0.5f ? 1 : 0;
    activeLatency = latencyFor (lastMulti == 1, lastPhase, lastOs == 1);
    setLatencySamples (activeLatency);
    fadeIn = 0;
}

//------------------------------------------------------------------ phase linéaire : passe-bas RIF symétriques (Kaiser)
static double besselI0 (double x)
{
    double s = 1.0, t = 1.0;
    for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; if (t < 1e-12 * s) break; }
    return s;
}

void CompMixProcessor::designFir (const std::array<float, 3>& xo)
{
    const int N = firLen, M = (N - 1) / 2;
    const double beta = 7.5, i0b = besselI0 (beta);
    for (int k = 0; k < 3; ++k)
    {
        AudioBuffer<float> ir (1, N);
        const double fc = xo[(size_t) k] / sr;
        double sum = 0.0;
        for (int n = 0; n < N; ++n)
        {
            const double m = n - M;
            const double sinc = m == 0 ? 2.0 * fc : std::sin (2.0 * cm::kPi * fc * m) / (cm::kPi * m);
            const double r = m / (double) M;
            const double w = besselI0 (beta * std::sqrt (jmax (0.0, 1.0 - r * r))) / i0b;
            const double h = sinc * w;
            ir.setSample (0, n, (float) h);
            sum += h;
        }
        ir.applyGain ((float) (1.0 / sum));             // gain exact de 1 dans le grave : somme parfaite
        lpConv[k]->loadImpulseResponse (std::move (ir), sr, dsp::Convolution::Stereo::no, dsp::Convolution::Trim::no, dsp::Convolution::Normalise::no);
    }
    firXo = xo;
    firReady = true;
}

//==============================================================================
void CompMixProcessor::Fifo::push (const float* x, int n)
{
    int s1, n1, s2, n2;
    fifo.prepareToWrite (n, s1, n1, s2, n2);
    if (n1 > 0) std::copy (x, x + n1, data.begin() + s1);
    if (n2 > 0) std::copy (x + n1, x + n1 + n2, data.begin() + s2);
    fifo.finishedWrite (n1 + n2);
}

int CompMixProcessor::Fifo::pull (float* dst, int n)
{
    int s1, n1, s2, n2;
    fifo.prepareToRead (n, s1, n1, s2, n2);
    if (n1 > 0) std::copy (data.begin() + s1, data.begin() + s1 + n1, dst);
    if (n2 > 0) std::copy (data.begin() + s2, data.begin() + s2 + n2, dst + n1);
    fifo.finishedRead (n1 + n2);
    return n1 + n2;
}

//==============================================================================
void CompMixProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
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

    //-------------------------------------------------------------- mode, latence
    const bool multi = pMulti->load() > 0.5f;
    const int phase = (int) pPhase->load();
    const bool osOn = pOs->load() > 0.5f;
    if ((multi ? 1 : 0) != lastMulti || phase != lastPhase || (osOn ? 1 : 0) != lastOs)
    {
        lastMulti = multi ? 1 : 0; lastPhase = phase; lastOs = osOn ? 1 : 0;
        activeLatency = latencyFor (multi, phase, osOn);
        dryDelay.clear(); xDelay.clear();
        if (os != nullptr) os->reset();
        tube1x.reset(); tube4x.reset();
        for (auto& x : xoMin) x.reset();
        apLow3.reset(); apHigh1.reset();
        for (auto& c : cell) c.reset();
        for (auto& g : cellGain) g = 1.0;
        single.reset(); singleGain = 1.0;
        holdOut[0] = lastOut[0]; holdOut[1] = lastOut[1];    // le dernier échantillon sorti s'efface pendant le fondu : aucun saut
        fadeIn = (int) (0.03 * sr);
    }
    const int firLat = multi && phase == 1 ? (firLen - 1) / 2 : 0;

    float* out[2] = { buffer.getWritePointer (0), buffer.getWritePointer (numCh > 1 ? 1 : 0) };
    const float* inR = buffer.getReadPointer (numCh > 1 ? 1 : 0);
    for (int i = 0; i < n; ++i) { dryBuf.setSample (0, i, out[0][i]); dryBuf.setSample (1, i, inR[i]); }

    //-------------------------------------------------------------- détecteurs
    const float hpf = pHpf->load(), hf = pHf->load();
    if (std::abs (hpf - lastHpf) > 0.01f || std::abs (hf - lastHf) > 0.01f)
    {
        lastHpf = hpf; lastHf = hf;
        for (int b = 0; b < kBands; ++b)
        {
            if (hpf <= 20.5f) scHpf[b][0].setIdentity(); else scHpf[b][0].highPass (hpf, 0.7071, sr);
            if (hf < 0.05f) scHf[b].setIdentity(); else scHf[b].highShelf (2500.0, cm::hfEmphasisDb (hf), sr);
        }
    }

    const double aS = 1.0 - std::exp (-1.0 / (0.02 * sr));   // lissage des réglages : 20 ms
    const double peakT = cm::peakReductionGain (pPeak->load());
    const bool limit = pLimit->load() > 0.5f;
    float grMax = 0.0f;
    float bandGr[kBands] { 0, 0, 0, 0 };

    if (! multi)
    {
        //---------------------------------------------------------- mode simple : une cellule T4 (stéréo liée), boucle de contre-réaction
        const float* in[2] = { dryBuf.getReadPointer (0), dryBuf.getReadPointer (1) };
        float* wo[2] = { wetBuf.getWritePointer (0), wetBuf.getWritePointer (1) };
        double minGain = 1.0;
        for (int i = 0; i < n; ++i)
        {
            sPeak += (peakT - sPeak) * aS;
            double sc = 0.0;
            for (int ch = 0; ch < 2; ++ch)
            {
                const double y = in[ch][i] * singleGain;
                wo[ch][i] = (float) y;
                sc = jmax (sc, std::abs (scHf[0].process (scHpf[0][0].process (y, ch), ch)));
            }
            singleGain = single.process (sPeak * sc, limit);
            minGain = jmin (minGain, singleGain);
        }
        grMax = (float) -Decibels::gainToDecibels (minGain);
        for (int b = 0; b < kBands; ++b) cellGain[b] = 1.0;
    }
    else
    {
        //---------------------------------------------------------- séparation en 4 bandes
        const auto xo = crossovers();
        if (phase == 0)
        {
            if (xo != designedXo)
            {
                for (int k = 0; k < 3; ++k) xoMin[k].set (xo[(size_t) k], sr);
                apLow3.set (xo[2], sr); apHigh1.set (xo[0], sr);
                designedXo = xo;
            }
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    double lo, hi, b0, b1, b2, b3;
                    xoMin[1].split (dryBuf.getSample (ch, i), ch, lo, hi);
                    lo = apLow3.allpass (lo, ch);                   // les bandes basses suivent la phase de la coupure 3
                    hi = apHigh1.allpass (hi, ch);                  // les bandes hautes suivent la phase de la coupure 1
                    xoMin[0].split (lo, ch, b0, b1);
                    xoMin[2].split (hi, ch, b2, b3);
                    bandBuf[0].setSample (ch, i, (float) b0); bandBuf[1].setSample (ch, i, (float) b1);
                    bandBuf[2].setSample (ch, i, (float) b2); bandBuf[3].setSample (ch, i, (float) b3);
                }
        }
        else
        {
            dsp::AudioBlock<float> inBlk (dryBuf.getArrayOfWritePointers(), 2, (size_t) n);
            for (int k = 0; k < 3; ++k)
            {
                dsp::AudioBlock<float> lpBlk (lpBuf[k].getArrayOfWritePointers(), 2, (size_t) n);
                lpConv[k]->process (dsp::ProcessContextNonReplacing<float> (inBlk, lpBlk));
            }
            const int L = xDelay.getNumSamples();
            for (int i = 0; i < n; ++i)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    xDelay.setSample (ch, xDelayPos, dryBuf.getSample (ch, i));
                    const float xd = xDelay.getSample (ch, (xDelayPos - firLat + L) % L);
                    const float l0 = lpBuf[0].getSample (ch, i), l1 = lpBuf[1].getSample (ch, i), l2 = lpBuf[2].getSample (ch, i);
                    bandBuf[0].setSample (ch, i, l0);
                    bandBuf[1].setSample (ch, i, l1 - l0);
                    bandBuf[2].setSample (ch, i, l2 - l1);
                    bandBuf[3].setSample (ch, i, xd - l2);
                }
                xDelayPos = (xDelayPos + 1) % L;
            }
        }

        //---------------------------------------------------------- une cellule T4 par bande
        bool anySolo = false;
        for (int b = 0; b < kBands; ++b) anySolo = anySolo || band[b].solo->load() > 0.5f;
        double prT[kBands], mkT[kBands], mixT[kBands], onT[kBands];
        bool lim[kBands];
        for (int b = 0; b < kBands; ++b)
        {
            const bool byp = band[b].bypass->load() > 0.5f;
            prT[b]  = Decibels::decibelsToGain ((double) band[b].pr->load());
            mkT[b]  = byp ? 1.0 : Decibels::decibelsToGain ((double) band[b].gain->load());
            mixT[b] = byp ? 0.0 : band[b].mix->load() * 0.01;
            onT[b]  = anySolo ? (band[b].solo->load() > 0.5f ? 1.0 : 0.0) : 1.0;
            lim[b]  = limit || band[b].limit->load() > 0.5f;
        }
        double bandMin[kBands] { 1, 1, 1, 1 };
        for (int i = 0; i < n; ++i)
        {
            sPeak += (peakT - sPeak) * aS;
            double sum[2] { 0, 0 };
            for (int b = 0; b < kBands; ++b)
            {
                sBandPr[b] += (prT[b] - sBandPr[b]) * aS;
                sBandMakeup[b] += (mkT[b] - sBandMakeup[b]) * aS;
                sBandMix[b] += (mixT[b] - sBandMix[b]) * aS;
                sBandOn[b] += (onT[b] - sBandOn[b]) * aS;
                double sc = 0.0, y[2];
                for (int ch = 0; ch < 2; ++ch)
                {
                    const double x = bandBuf[b].getSample (ch, i);
                    y[ch] = x * cellGain[b];
                    sc = jmax (sc, std::abs (scHf[b].process (scHpf[b][0].process (y[ch], ch), ch)));
                    const double m = sBandMix[b];
                    const double o = x * (1.0 - m) + y[ch] * m * sBandMakeup[b];
                    sum[ch] += o * sBandOn[b];
                }
                cellGain[b] = cell[b].process (sPeak * sBandPr[b] * sc, lim[b]);
                bandMin[b] = jmin (bandMin[b], cellGain[b]);
            }
            wetBuf.setSample (0, i, (float) sum[0]);
            wetBuf.setSample (1, i, (float) sum[1]);
        }
        for (int b = 0; b < kBands; ++b) { bandGr[b] = (float) -Decibels::gainToDecibels (bandMin[b]); grMax = jmax (grMax, bandGr[b]); }
        singleGain = 1.0;
    }
    grDb = grMax;
    for (int b = 0; b < kBands; ++b) bandGrDb[b] = multi ? bandGr[b] : 0.0f;

    //-------------------------------------------------------------- GAIN + étages à lampes (suréchantillonnés 4x si demandé)
    const double gainT = Decibels::decibelsToGain (cm::gainDb (pGain->load()));
    for (int i = 0; i < n; ++i)
    {
        sGain += (gainT - sGain) * aS;
        wetBuf.setSample (0, i, (float) (wetBuf.getSample (0, i) * sGain));
        wetBuf.setSample (1, i, (float) (wetBuf.getSample (1, i) * sGain));
    }
    if (osOn && os != nullptr)
    {
        dsp::AudioBlock<float> blk (wetBuf.getArrayOfWritePointers(), 2, (size_t) n);
        auto up = os->processSamplesUp (blk);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = up.getChannelPointer ((size_t) ch);
            for (size_t i = 0; i < up.getNumSamples(); ++i) d[i] = (float) tube4x.process (d[i], ch);
        }
        os->processSamplesDown (blk);
    }
    else
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i) wetBuf.setSample (ch, i, (float) tube1x.process (wetBuf.getSample (ch, i), ch));

    //-------------------------------------------------------------- MIX (parallèle), OUTPUT, POWER
    const double mixT = pMix->load() * 0.01, outT = Decibels::decibelsToGain ((double) pOut->load()), powT = pPower->load() > 0.5f ? 1.0 : 0.0;
    const int D = dryDelay.getNumSamples();
    double outSum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        sMix += (mixT - sMix) * aS; sOut += (outT - sOut) * aS; sPower += (powT - sPower) * aS;
        double fade = 1.0, hold = 0.0;
        if (fadeIn > 0) { fade = 1.0 - (double) fadeIn / (0.03 * sr); hold = (1.0 - fade) * (1.0 - fade); --fadeIn; }
        for (int ch = 0; ch < 2; ++ch)
        {
            dryDelay.setSample (ch, dryPos, dryBuf.getSample (ch, i));
            const double dry = dryDelay.getSample (ch, (dryPos - activeLatency + D) % D);
            const double wet = wetBuf.getSample (ch, i);
            const double m = (dry * (1.0 - sMix) + wet * sMix) * sOut;
            const double o = (dry * (1.0 - sPower) + m * sPower) * fade + holdOut[ch] * hold;
            lastOut[ch] = o;
            if (ch < numCh) out[ch][i] = (float) o;
            outSum += 0.5 * o * o;
        }
        dryPos = (dryPos + 1) % D;
        monoTmp[(size_t) i] = numCh > 1 ? 0.5f * (out[0][i] + out[1][i]) : out[0][i];
    }
    outRms = (float) std::sqrt (outSum / n);
    postFifo.push (monoTmp.data(), n);
}

//==============================================================================
void CompMixProcessor::timerCallback()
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
    const int lat = latencyFor (pMulti->load() > 0.5f, (int) pPhase->load(), pOs->load() > 0.5f);
    if (lat != getLatencySamples()) setLatencySamples (lat);
    // phase linéaire : RIF recalculés quand les coupures bougent (après 80 ms sans mouvement)
    const auto xo = crossovers();
    const double now = Time::getMillisecondCounterHiRes() * 0.001;
    if (xo != pendingFirXo) { pendingFirXo = xo; lastXoChange = now; }
    else if (xo != firXo && now - lastXoChange > 0.08 && os != nullptr) designFir (xo);
}

int CompMixProcessor::paramIndexOf (const String& id) const
{
    auto& params = getParameters();
    for (int i = 0; i < params.size(); ++i)
        if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (params[i]))
            if (wp->paramID == id) return i;
    return -1;
}

int CompMixProcessor::ccForParam (int pi) const
{
    for (int c = 0; c < 128; ++c) if (ccMap[c].load() == pi) return c;
    return -1;
}

void CompMixProcessor::clearMidiFor (int pi)
{
    for (auto& x : ccMap) if (x.load() == pi) x = -1;
    if (learnParam.load() == pi) learnParam = -1;
}

void CompMixProcessor::setParam (const String& id, float realValue)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (realValue));
        p->endChangeGesture();
    }
}

//==============================================================================
const std::vector<CompMixProcessor::FactoryPreset>& CompMixProcessor::factoryPresets()
{
    static const std::vector<FactoryPreset> p = {
        { "Default",            {} },
        { "Vocal Leveler",      { { "peak", 52 }, { "gain", 58 }, { "hpf", 80 }, { "hf", 20 } } },
        { "Vocal Smooth Limit", { { "peak", 46 }, { "gain", 60 }, { "limit", 1 }, { "hpf", 100 } } },
        { "Parallel Vocal",     { { "peak", 70 }, { "gain", 66 }, { "mix", 45 }, { "hpf", 90 } } },
        { "Bass Even",          { { "peak", 55 }, { "gain", 57 }, { "hpf", 20 } } },
        { "Bass Limit",         { { "peak", 60 }, { "gain", 58 }, { "limit", 1 } } },
        { "Acoustic Guitar",    { { "peak", 42 }, { "gain", 55 }, { "hpf", 120 }, { "hf", 10 } } },
        { "Gentle Bus Glue",    { { "peak", 34 }, { "gain", 52 }, { "hpf", 150 }, { "mix", 70 } } },
        { "Drum Room Squash",   { { "peak", 85 }, { "gain", 72 }, { "limit", 1 }, { "mix", 40 } } },
        { "De-Harsh (HF)",      { { "peak", 40 }, { "gain", 53 }, { "hf", 85 }, { "hpf", 200 } } },
        { "Multi Vocal",        { { "multi", 1 }, { "peak", 50 }, { "gain", 56 }, { "xo1", 160 }, { "xo2", 1200 }, { "xo3", 6500 },
                                  { "b1_pr", -6 }, { "b3_pr", 2 }, { "b4_pr", 4 }, { "b4_mix", 80 } } },
        { "Multi Mix Glue",     { { "multi", 1 }, { "peak", 38 }, { "gain", 53 }, { "xo1", 120 }, { "xo2", 800 }, { "xo3", 5000 },
                                  { "b1_pr", 2 }, { "b2_pr", -2 }, { "b4_pr", -3 }, { "mix", 80 } } },
        { "Multi Bass Control", { { "multi", 1 }, { "peak", 55 }, { "gain", 57 }, { "xo1", 90 }, { "xo2", 400 }, { "xo3", 2500 },
                                  { "b1_pr", 4 }, { "b2_pr", 2 }, { "b4_pr", -6 }, { "b4_mix", 60 } } },
    };
    return p;
}

int CompMixProcessor::getNumPrograms() { return (int) factoryPresets().size(); }
const String CompMixProcessor::getProgramName (int i) { return isPositiveAndBelow (i, (int) factoryPresets().size()) ? String (factoryPresets()[(size_t) i].name) : String(); }
void CompMixProcessor::setCurrentProgram (int i) { if (isPositiveAndBelow (i, getNumPrograms())) loadFactoryPreset (i); }

void CompMixProcessor::loadFactoryPreset (int index)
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

ValueTree CompMixProcessor::savePresetTree() const
{
    ValueTree t ("COMPMIXPRESET");
    for (auto* p : getParameters())
        if (auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (p))
            if (wp->paramID != "power")
                t.setProperty (wp->paramID, p->getValue(), nullptr);
    return t;
}

void CompMixProcessor::loadPresetTree (const ValueTree& t, const String& name)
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
void CompMixProcessor::getStateInformation (MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("uiSize", uiSizeIdx.load(), nullptr);
    state.setProperty ("glow", glowIdx.load(), nullptr);
    state.setProperty ("meter", meterMode.load(), nullptr);
    state.setProperty ("band", selectedBand.load(), nullptr);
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

void CompMixProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto t = ValueTree::fromXml (*xml);
        if (! t.isValid()) return;
        apvts.replaceState (t);
        uiSizeIdx     = (int) t.getProperty ("uiSize", -1);
        uiSizeIdx = -1;   // NINEHANDS_SIZE_SESSION : la fenetre rouvre a la taille par defaut du plugin (taille de l'instance gardee pendant la session seulement)
        glowIdx       = jlimit (0, 3, (int) t.getProperty ("glow", 3));
        meterMode     = jlimit (0, 2, (int) t.getProperty ("meter", 0));
        selectedBand  = jlimit (0, kBands - 1, (int) t.getProperty ("band", 0));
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

AudioProcessorEditor* CompMixProcessor::createEditor() { return nullptr; }
// 509 : createPluginFilter fourni par 509
