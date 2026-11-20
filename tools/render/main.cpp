#include <map>
// Vérifications de 509 hors plugin : la chaîne fait passer de la musique de test, puis captures PNG de la fenêtre
#include "PluginEditor.h"
#include <random>
using namespace juce;

struct TestMusic
{
    double fs; std::mt19937 rng { 11 }; std::normal_distribution<double> nd { 0.0, 1.0 };
    double t = 0, bassPh = 0, padPh[3] {}, snLp = 0, hatHp = 0, hatX = 0, bLp = 0;
    explicit TestMusic (double f) : fs (f) {}
    void next (float& L, float& R)
    {
        const double bpm = 124.0, beat = t * bpm / 60.0, b = std::fmod (beat, 1.0);
        const double kick = std::exp (-b * 9.0) * std::sin (2 * MathConstants<double>::pi * (48.0 * b + 140.0 * (1 - std::exp (-b * 30.0)) / 30.0)) * 0.9;
        const int beatN = (int) std::floor (beat) % 4;
        double sn = 0;
        if (beatN == 1 || beatN == 3) { snLp += 0.35 * (nd (rng) - snLp); sn = (snLp * 0.9 + std::sin (2 * MathConstants<double>::pi * 190 * b) * 0.4) * std::exp (-b * 14.0) * 0.8; }
        const double h16 = std::fmod (beat * 4.0, 1.0);
        const double w = nd (rng); const double hp = w - hatX; hatX = w; hatHp = 0.6 * hatHp + 0.4 * hp;
        const double hat = hatHp * std::exp (-h16 * 30.0) * 0.22;
        static const double notes[4] = { 41.2, 41.2, 49.0, 36.7 };
        bassPh += notes[(int) std::floor (beat / 4.0) % 4] / fs; bassPh -= std::floor (bassPh);
        const double saw = 2.0 * bassPh - 1.0; bLp += 0.08 * (saw - bLp);
        const double bass = bLp * 0.55;
        double pad = 0; static const double pf[3] = { 220.0, 277.2, 329.6 };
        for (int k = 0; k < 3; ++k) { padPh[k] += pf[k] / fs; pad += std::sin (2 * MathConstants<double>::pi * padPh[k]) * 0.06; }
        const double m = (kick + sn + bass + pad) * 0.5;
        L = (float) (m + hat + pad * 0.3); R = (float) (m + hat * 0.6 - pad * 0.3);
        t += 1.0 / fs;
    }
};

static void snap (Component& c, const File& out, float scale = 1.0f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
    out.deleteFile();
    FileOutputStream os (out); PNGImageFormat png; png.writeImageToStream (img, os);
    std::printf ("  -> %s (%d x %d)\n", out.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
}

//------------------------------------------------------------------ analyse de qualité (NineRender analyse)
static void allPower (NineProcessor& p, bool on) { for (int m = 0; m < NineProcessor::kMods; ++m) p.setValue (m, "power", on ? 1.0f : 0.0f); }
static void pumpParams (NineProcessor& p, double fs, int bs, double sec)
{
    AudioBuffer<float> b (2, bs); MidiBuffer mi;
    for (int k = 0; k < (int) (sec * fs / bs); ++k) { b.clear(); p.processBlock (b, mi); if (k % 8 == 0) MessageManager::getInstance()->runDispatchLoopUntil (1); }
    MessageManager::getInstance()->runDispatchLoopUntil (60);
    for (int k = 0; k < 8; ++k) { b.clear(); p.processBlock (b, mi); }
}
// impulsion : position de la crête et gain (doit valoir la latence annoncée, gain 1 si tout est contourné)
static void impulse (NineProcessor& p, double fs, int bs, const char* what)
{
    pumpParams (p, fs, bs, 0.5);
    const int N = 16384; AudioBuffer<float> b (2, bs); MidiBuffer mi;
    int pos = -1; float pk = 0; double energy = 0;
    for (int s0 = 0; s0 < N; s0 += bs)
    {
        b.clear(); if (s0 == 0) { b.setSample (0, 0, 0.25f); b.setSample (1, 0, 0.25f); }
        p.processBlock (b, mi);
        for (int i = 0; i < bs; ++i) { const float x = b.getSample (0, i); energy += (double) x * x; if (std::abs (x) > pk) { pk = std::abs (x); pos = s0 + i; } }
    }
    std::printf ("  %-34s latence annoncee %5d  crete a %5d  %s  gain crete %+6.2f dB  energie %+6.2f dB\n", what, p.getLatencySamples(), pos,
                 pos == p.getLatencySamples() ? "OK " : "ECART", Decibels::gainToDecibels (pk / 0.25f), Decibels::gainToDecibels (std::sqrt (energy) / 0.25f));
}
// plus grand saut entre deux échantillons sur un sinus de 100 Hz pendant qu'une action est faite (détection de clics)
static double clickTest (NineProcessor& p, double fs, int bs, std::function<void()> action)
{
    AudioBuffer<float> b (2, bs); MidiBuffer mi; double ph = 0, last = 0, base = 0, worst = 0;
    auto run = [&] (int blocks, double& acc)
    {
        for (int k = 0; k < blocks; ++k)
        {
            for (int i = 0; i < bs; ++i) { const float x = (float) (0.3 * std::sin (ph)); ph += 2 * MathConstants<double>::pi * 100.0 / fs; b.setSample (0, i, x); b.setSample (1, i, x); }
            p.processBlock (b, mi);
            for (int i = 0; i < bs; ++i) { const double y = b.getSample (0, i); acc = jmax (acc, std::abs (y - last)); last = y; }
            if (k % 4 == 0) MessageManager::getInstance()->runDispatchLoopUntil (1);
        }
    };
    run ((int) (0.6 * fs / bs), base); base = 0; run ((int) (0.3 * fs / bs), base);
    action();
    run ((int) (0.5 * fs / bs), worst);
    return worst / jmax (1.0e-9, base);
}

static int analyse()
{
    const double fs = 48000.0; const int bs = 256;
    std::printf ("\n=== Alignement (impulsion) ===\n");
    for (int q = 0; q < 2; ++q)
    {
        NineProcessor p; p.prepareToPlay (fs, bs); p.applyQuality (q); pumpParams (p, fs, bs, 0.3);
        std::printf (" OS %s\n", q ? "4x" : "1x");
        allPower (p, false); impulse (p, fs, bs, "tout contourne");
        for (int m = 0; m < NineProcessor::kMods; ++m) { allPower (p, false); p.setValue (m, "power", 1.0f); impulse (p, fs, bs, (String (NineProcessor::modName (m)) + " seul (neutre)").toRawUTF8()); }
        allPower (p, true); impulse (p, fs, bs, "tout allume (neutre)");
    }

    std::printf ("\n=== Charge de chaque moteur seul (preset Bus master, allume puis eteint) ===\n");
    for (int q = 0; q < 2; ++q)
    {
        NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); p.applyQuality (q); pumpParams (p, fs, bs, 0.3);
        for (int m = 0; m < NineProcessor::kMods; ++m)
            for (int on = 1; on >= 0; --on)
            {
                p.setValue (m, "power", (float) on); pumpParams (p, fs, bs, 0.2);
                TestMusic tm (fs); AudioBuffer<float> b (2, bs); MidiBuffer mi;
                const int blocks = (int) (10.0 * fs / bs);
                double t0 = Time::getMillisecondCounterHiRes();
                for (int k = 0; k < blocks; ++k)
                {
                    for (int i = 0; i < bs; ++i) { float l, r; tm.next (l, r); b.setSample (0, i, l); b.setSample (1, i, r); }
                    p.child (m).processBlock (b, mi);
                }
                std::printf ("  OS %s  %-8s %-7s %6.2f %% d'un coeur\n", q ? "4x" : "1x", NineProcessor::modName (m), on ? "allume" : "eteint", (Time::getMillisecondCounterHiRes() - t0) / 100.0);
                p.setValue (m, "power", 1.0f);
            }
    }
    std::printf ("\n=== Charge processeur (48 kHz, blocs de 256, 20 s de musique) ===\n");
    for (int q = 0; q < 2; ++q)
        for (int cfg = -1; cfg < NineProcessor::kMods + 1; ++cfg)
        {
            NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); p.applyQuality (q);
            if (cfg >= 0 && cfg < NineProcessor::kMods) { allPower (p, false); p.setValue (cfg, "power", 1.0f); }
            if (cfg == NineProcessor::kMods) allPower (p, false);
            pumpParams (p, fs, bs, 0.3);
            TestMusic tm (fs); AudioBuffer<float> b (2, bs); MidiBuffer mi;
            const int blocks = (int) (20.0 * fs / bs);
            double t0 = Time::getMillisecondCounterHiRes();
            for (int k = 0; k < blocks; ++k)
            {
                for (int i = 0; i < bs; ++i) { float l, r; tm.next (l, r); b.setSample (0, i, l); b.setSample (1, i, r); }
                p.processBlock (b, mi);
            }
            const double ms = Time::getMillisecondCounterHiRes() - t0;
            const char* nm = cfg < 0 ? "tranche complete" : cfg == NineProcessor::kMods ? "tout contourne" : NineProcessor::modName (cfg);
            std::printf ("  OS %s  %-18s %6.2f %% d'un coeur\n", q ? "4x" : "1x", nm, ms / 200.0);
        }

    std::printf ("\n=== Clics (saut max / saut normal, sinus 100 Hz ; 1.0 = aucun clic) ===\n");
    {
        NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); pumpParams (p, fs, bs, 0.3);
        for (int m = 0; m < NineProcessor::kMods; ++m)
        {
            const double off = clickTest (p, fs, bs, [&] { p.setValue (m, "power", 0.0f); });
            const double on  = clickTest (p, fs, bs, [&] { p.setValue (m, "power", 1.0f); });
            std::printf ("  %-8s arret %5.2f   marche %5.2f\n", NineProcessor::modName (m), off, on);
        }
        std::printf ("  ordre QMix > PreMix > CompMix > LMix : %5.2f\n", clickTest (p, fs, bs, [&] { p.setOrder ({ 2, 0, 1, 3 }); }));
        std::printf ("  retour a l'ordre d'origine          : %5.2f\n", clickTest (p, fs, bs, [&] { p.setOrder ({ 0, 1, 2, 3 }); }));
        std::printf ("  console Vintage > Crisp                  : %5.2f\n", clickTest (p, fs, bs, [&] { p.setValue (0, "model", 4.0f); }));
        std::printf ("  TRIM entree +6 dB                   : %5.2f\n", clickTest (p, fs, bs, [&] { p.trimIn->setValueNotifyingHost (p.trimIn->convertTo0to1 (6.0f)); }));
        std::printf ("  OS 4x > 1x                          : %5.2f\n", clickTest (p, fs, bs, [&] { p.applyQuality (0); }));
        std::printf ("  preset Voix pop                     : %5.2f\n", clickTest (p, fs, bs, [&] { p.setCurrentProgram (2); }));
    }

    std::printf ("\n=== Veille des modules eteints ===\n");
    {
        NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); pumpParams (p, fs, bs, 0.3);
        // reveil apres veille : clic ?
        for (int m = 0; m < NineProcessor::kMods; ++m)
        {
            p.setValue (m, "power", 0.0f);
            clickTest (p, fs, bs, [] {});                              // laisse le temps de s'endormir (> 250 ms)
            std::printf ("  %-8s reveil apres veille : clic %5.2f\n", NineProcessor::modName (m), clickTest (p, fs, bs, [&] { p.setValue (m, "power", 1.0f); }));
        }
        // MIDI : CC 20 appris sur CompMix Power, module en veille puis rallume par le CC
        p.learn (NineProcessor::mComp, "power");
        AudioBuffer<float> b (2, bs); MidiBuffer mi;
        mi.addEvent (MidiMessage::controllerEvent (1, 20, 127), 0);
        p.processBlock (b, mi); mi.clear(); pumpParams (p, fs, bs, 0.1);
        mi.addEvent (MidiMessage::controllerEvent (1, 20, 0), 0); p.processBlock (b, mi); mi.clear(); pumpParams (p, fs, bs, 0.6);
        const bool offOk = ! p.moduleOn (NineProcessor::mComp);
        mi.addEvent (MidiMessage::controllerEvent (1, 20, 127), 0); p.processBlock (b, mi); mi.clear(); pumpParams (p, fs, bs, 0.1);
        std::printf ("  MIDI CC 20 -> CompMix : coupe %s, rallume depuis la veille %s\n", offOk ? "OK" : "ECHEC", p.moduleOn (NineProcessor::mComp) ? "OK" : "ECHEC");
    }

    std::printf ("\n=== Qualite audio (FFT 65536, 48 kHz) ===\n");
    {
        auto measure = [&] (int q, int preset, double f0, float amp, double& thdn, double& alias, double& noise, int only = -1)
        {
            NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (preset); p.applyQuality (q);
            if (only >= 0) { allPower (p, false); p.setValue (only, "power", 1.0f); }
            pumpParams (p, fs, bs, 0.3);
            const int N = 1 << 16; std::vector<float> y; y.reserve ((size_t) N * 2);
            AudioBuffer<float> b (2, bs); MidiBuffer mi; double ph = 0;
            const int total = N + (int) fs;                                   // 1 s de mise en régime
            for (int s0 = 0; s0 < total; s0 += bs)
            {
                for (int i = 0; i < bs; ++i) { const float x = amp * (float) std::sin (ph); ph += 2 * MathConstants<double>::pi * f0 / fs; b.setSample (0, i, x); b.setSample (1, i, x); }
                p.processBlock (b, mi);
                for (int i = 0; i < bs; ++i) y.push_back (b.getSample (0, i));
            }
            dsp::FFT fft (16); std::vector<float> buf ((size_t) N * 2, 0.0f);
            for (int i = 0; i < N; ++i) { const double x2 = 2 * MathConstants<double>::pi * i / (N - 1); const double w = 0.35875 - 0.48829 * std::cos (x2) + 0.14128 * std::cos (2 * x2) - 0.01168 * std::cos (3 * x2); buf[(size_t) i] = (float) (y[y.size() - (size_t) N + (size_t) i] * w); }
            fft.performFrequencyOnlyForwardTransform (buf.data());
            const double bin = fs / N; const int k0 = (int) std::round (f0 / bin);
            double fund = 0, harm = 0, rest = 0, al = 0;
            for (int k = 1; k < N / 2; ++k)
            {
                const double e = (double) buf[(size_t) k] * buf[(size_t) k], f = k * bin;
                if (std::abs (k - k0) <= 8) { fund += e; continue; }
                if (f < 20.0 || f > 20000.0) continue;
                bool isHarm = false;
                for (int h = 2; h * f0 < fs * 0.5; ++h) if (std::abs (f - h * f0) <= 8 * bin) isHarm = true;
                if (isHarm) harm += e; else { rest += e; al = jmax (al, e); }
            }
            thdn = 10 * std::log10 ((harm + rest) / fund); alias = 10 * std::log10 (al / fund); noise = 10 * std::log10 (rest / fund);
        };
        const char* pn[2] = { "Default (neutre)", "Bus master (pousse)" };
        for (int pr = 0; pr < 2; ++pr)
            for (int q = 0; q < 2; ++q)
            {
                double t1, a1, n1, t2, a2, n2;
                measure (q, pr, 1000.0, 0.25f, t1, a1, n1);
                measure (q, pr, 7919.0, 0.25f, t2, a2, n2);
                std::printf ("  %-20s OS %s  1 kHz -12 dBFS : THD+N %6.1f dB | 7,9 kHz : THD+N %6.1f dB, plus fort produit hors harmoniques (repliement) %6.1f dB\n",
                             pn[pr], q ? "4x" : "1x", t1, t2, a2);
            }
        for (int m = 0; m < NineProcessor::kMods; ++m)
            for (int pr = 0; pr < 2; ++pr)
            {
                double t1, a1, n1, t2, a2, n2;
                measure (1, pr, 1000.0, 0.25f, t1, a1, n1, m);
                measure (1, pr, 7919.0, 0.25f, t2, a2, n2, m);
                std::printf ("    %-8s seul, %-20s 1 kHz THD+N %6.1f dB (bruit/autres %6.1f) | 7,9 kHz repliement %6.1f dB\n", NineProcessor::modName (m), pn[pr], t1, n1, a2);
            }
        // bruit de fond : silence en entrée, tout allumé, preset pousse
        NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); pumpParams (p, fs, bs, 0.3);
        AudioBuffer<float> b (2, bs); MidiBuffer mi; double e = 0; int cnt = 0;
        for (int k = 0; k < (int) (2.0 * fs / bs); ++k) { b.clear(); p.processBlock (b, mi); for (int i = 0; i < bs; ++i) { e += (double) b.getSample (0, i) * b.getSample (0, i); ++cnt; } }
        std::printf ("  bruit de fond (silence, Bus master, gain total ~ +12 dB) : %.1f dBFS RMS\n", 10 * std::log10 (e / cnt + 1e-30));
        // réponse en fréquence, tranche neutre (sinus balayé)
        std::printf ("  reponse neutre (tout allume, Default, OS 4x) :");
        for (double f : { 20.0, 50.0, 100.0, 1000.0, 5000.0, 10000.0, 16000.0, 20000.0 })
        {
            NineProcessor q; q.prepareToPlay (fs, bs); q.applyQuality (1); pumpParams (q, fs, bs, 0.2);
            double ph = 0, ein = 0, eout = 0; AudioBuffer<float> bb (2, bs);
            for (int k = 0; k < (int) (0.5 * fs / bs); ++k)
            {
                for (int i = 0; i < bs; ++i) { const float x = 0.1f * (float) std::sin (ph); ph += 2 * MathConstants<double>::pi * f / fs; bb.setSample (0, i, x); bb.setSample (1, i, x); if (k > 40) ein += (double) x * x; }
                q.processBlock (bb, mi);
                for (int i = 0; i < bs; ++i) if (k > 40) eout += (double) bb.getSample (0, i) * bb.getSample (0, i);
            }
            std::printf ("  %g Hz %+.2f", f, 10 * std::log10 (eout / ein));
        }
        std::printf (" dB\n");
    }

    std::printf ("\n=== Cas extremes ===\n");
    {
        NineProcessor p; p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); pumpParams (p, fs, bs, 0.3);
        AudioBuffer<float> b (2, bs); MidiBuffer mi; std::mt19937 rng (3); std::normal_distribution<float> nd;
        auto test = [&] (const char* nm, std::function<float (int)> gen, double sec)
        {
            double pk = 0, t0 = Time::getMillisecondCounterHiRes(); bool bad = false; int n = 0;
            for (int k = 0; k < (int) (sec * fs / bs); ++k)
            {
                for (int i = 0; i < bs; ++i) { const float x = gen (n++); b.setSample (0, i, x); b.setSample (1, i, x * 0.9f); }
                p.processBlock (b, mi);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) { const float y = b.getSample (c, i); if (! std::isfinite (y)) bad = true; pk = jmax (pk, (double) std::abs (y)); }
            }
            const double ms = Time::getMillisecondCounterHiRes() - t0;
            std::printf ("  %-30s crete sortie %+7.2f dBFS  %s  charge %5.2f %%\n", nm, Decibels::gainToDecibels (pk, -200.0), bad ? "NaN/Inf !" : "fini     ", ms / (sec * 10.0));
        };
        test ("bruit blanc +24 dBFS", [&] (int) { return nd (rng) * 16.0f; }, 3.0);
        test ("continu (DC) +6 dBFS", [&] (int) { return 2.0f; }, 3.0);
        test ("silence", [&] (int) { return 0.0f; }, 5.0);
        test ("niveau denormal 1e-38", [&] (int) { return 1.0e-38f; }, 5.0);
        test ("sinus 19 kHz -1 dBFS", [&] (int n) { return 0.89f * (float) std::sin (2 * MathConstants<double>::pi * 19000.0 * n / fs); }, 3.0);
    }

    std::printf ("\n=== Piste mono et blocs irreguliers ===\n");
    {
        NineProcessor p; p.setPlayConfigDetails (1, 1, fs, bs); p.prepareToPlay (fs, bs); p.loadFactoryPreset (20); pumpParams (p, fs, bs, 0.3);
        AudioBuffer<float> b (1, 1024); MidiBuffer mi; bool bad = false; double pk = 0; std::mt19937 rng (5);
        for (int k = 0; k < 400; ++k)
        {
            const int n = 1 + (int) (rng() % 1024);
            AudioBuffer<float> part (b.getArrayOfWritePointers(), 1, 0, n);
            for (int i = 0; i < n; ++i) part.setSample (0, i, 0.4f * (float) std::sin (0.05 * (k * 1024 + i)));
            p.processBlock (part, mi);
            for (int i = 0; i < n; ++i) { const float y = part.getSample (0, i); if (! std::isfinite (y)) bad = true; pk = jmax (pk, (double) std::abs (y)); }
        }
        std::printf ("  mono, blocs de 1 a 1024 (bloc annonce 256) : crete %+6.2f dBFS  %s\n", Decibels::gainToDecibels (pk), bad ? "NaN/Inf !" : "fini");
    }
    return 0;
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    if (argc > 1 && String (argv[1]) == "analyse") return analyse();
    if (argc > 1 && String (argv[1]) == "presets")
    {
        for (int i = 0; i < NineProcessor::factoryPresets().size(); ++i)
        {
            NineProcessor q; q.prepareToPlay (48000.0, 256); q.loadFactoryPreset (i);
            TestMusic tm (48000.0); AudioBuffer<float> b (2, 256); MidiBuffer mi; double pk = 0; bool bad = false;
            for (int k = 0; k < (int) (3.0 * 48000 / 256); ++k)
            {
                for (int j = 0; j < 256; ++j) { float l, r; tm.next (l, r); const float att = (float) std::pow (10.0, -std::atof (std::getenv ("ATT") ? std::getenv ("ATT") : "0") / 20.0); b.setSample (0, j, l * att); b.setSample (1, j, r * att); }
                q.processBlock (b, mi);
                for (int c = 0; c < 2; ++c) for (int j = 0; j < 256; ++j) { const float x = b.getSample (c, j); if (! std::isfinite (x)) bad = true; pk = jmax (pk, (double) std::abs (x)); }
            }
            std::printf ("%2d %-40s crete %6.2f dBFS  LUFS-S %6.1f  GR comp %5.1f  GR lim %5.1f %s\n", i, q.presetName.toRawUTF8(), Decibels::gainToDecibels (pk),
                         q.outShortTerm.load(), q.comp.grDb.load(), q.lim.grMax.load(), bad ? "NaN !" : "");
        }
        return 0;
    }
    if (argc > 1 && String (argv[1]) == "params")
    {
        NineProcessor q;
        for (int m = 0; m < NineProcessor::kMods; ++m)
            for (auto* pr : q.child (m).getParameters())
                if (auto* rp = dynamic_cast<RangedAudioParameter*> (pr))
                {
                    if (rp->paramID.startsWith ("b") && rp->paramID.length() > 2 && ! rp->paramID.startsWith ("b1_") && rp->paramID[2] == '_' ) continue;
                    String vals; if (rp->isDiscrete() && rp->getNumSteps() < 16) for (int k = 0; k < rp->getNumSteps(); ++k) vals << rp->getText ((float) k / jmax (1, rp->getNumSteps() - 1), 20) << "|";
                    std::printf ("%d %-12s %8.2f..%8.2f def %8.2f %s\n", m, rp->paramID.toRawUTF8(), rp->getNormalisableRange().start, rp->getNormalisableRange().end, rp->convertFrom0to1 (rp->getDefaultValue()), vals.toRawUTF8());
                }
        return 0;
    }
    if (argc > 1 && String (argv[1]) == "jitter")
    {
        // paramètres qui bougent tout seuls (sans action de l'utilisateur)
        NineProcessor q; q.prepareToPlay (48000.0, 256); q.loadFactoryPreset (20);
        auto* e = q.createEditor(); e->setSize (ui::kW, ui::kH);
        TestMusic tm (48000.0); AudioBuffer<float> b (2, 256); MidiBuffer mi;
        std::vector<float> last; for (auto* pr : q.getParameters()) last.push_back (pr->getValue());
        std::map<String, int> moves;
        for (int f = 0; f < 120; ++f)
        {
            for (int k = 0; k < 6; ++k) { for (int i = 0; i < 256; ++i) { float l, r; tm.next (l, r); b.setSample (0, i, l); b.setSample (1, i, r); } q.processBlock (b, mi); }
            MessageManager::getInstance()->runDispatchLoopUntil (33);
            int i = 0;
            for (auto* pr : q.getParameters())
            {
                const float v = pr->getValue();
                if (std::abs (v - last[(size_t) i]) > 1.0e-5f) { moves[pr->getName (40)]++; last[(size_t) i] = v; }
                ++i;
            }
        }
        for (auto& [n, c] : moves) std::printf ("%s : %d changements\n", n.toRawUTF8(), c);
        std::printf ("total %d parametres instables\n", (int) moves.size());
        delete e; return 0;
    }
    if (argc > 1 && String (argv[1]) == "bench")
    {
        // coût de l'interface : une image complète, puis 30 images/s de rafraîchissement des écrans et vumètres
        auto* pp = new NineProcessor(); pp->prepareToPlay (48000.0, 256);
        auto* e = dynamic_cast<NineEditor*> (pp->createEditor()); e->setSize (ui::kW, ui::kH);
        Image im (Image::RGB, e->getWidth(), e->getHeight(), true);
        auto t0 = Time::getMillisecondCounterHiRes();
        { Graphics g (im); e->paintEntireComponent (g, false); }
        auto t1 = Time::getMillisecondCounterHiRes();
        { Graphics g (im); e->paintEntireComponent (g, false); }
        auto t2 = Time::getMillisecondCounterHiRes();
        double part = 0;
        for (int k = 0; k < 30; ++k)
            for (auto* c : e->getChildren())
            {
                const auto b = c->getBounds();
                Graphics g (im); g.reduceClipRegion (b);
                auto a = Time::getMillisecondCounterHiRes();
                e->paintEntireComponent (g, false);
                part += Time::getMillisecondCounterHiRes() - a;
            }
        for (auto* c : e->getChildren())
        {
            Graphics g (im); g.reduceClipRegion (c->getBounds());
            auto a = Time::getMillisecondCounterHiRes();
            for (int k = 0; k < 10; ++k) e->paintEntireComponent (g, false);
            std::printf ("  %-12s %4d x %3d : %.2f ms\n", typeid (*c).name(), c->getWidth(), c->getHeight(), (Time::getMillisecondCounterHiRes() - a) / 10);
        }
        std::printf ("premiere image %.1f ms, image complete %.1f ms, 1 s de rafraichissement des zones animees %.1f ms\n", t1 - t0, t2 - t1, part);
        delete e; delete pp;     // suppression du plugin de la piste
        std::printf ("destruction OK\n");
        return 0;
    }
    const File dir = argc > 1 ? File (argv[1]) : File::getCurrentWorkingDirectory();
    const double fs = 48000.0; const int bs = 256;

    NineProcessor p;
    p.prepareToPlay (fs, bs);
    p.loadFactoryPreset (20);

    TestMusic tm (fs);
    AudioBuffer<float> buf (2, bs); MidiBuffer midi;
    double inPk = 0, outPk = 0, outRms = 0; int64 count = 0; bool bad = false;
    auto run = [&] (double seconds)
    {
        for (int k = 0; k < (int) (seconds * fs / bs); ++k)
        {
            for (int i = 0; i < bs; ++i) { float l, r; tm.next (l, r); buf.setSample (0, i, l); buf.setSample (1, i, r); inPk = jmax (inPk, (double) std::abs (l)); }
            p.processBlock (buf, midi);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i)
            {
                const float x = buf.getSample (c, i);
                if (! std::isfinite (x)) bad = true;
                outPk = jmax (outPk, (double) std::abs (x)); outRms += (double) x * x; ++count;
            }
        }
    };
    run (4.0);
    std::printf ("509 : entree crete %.2f dBFS, sortie crete %.2f dBFS, RMS %.2f dBFS, latence %d, NaN : %s\n",
                 Decibels::gainToDecibels (inPk), Decibels::gainToDecibels (outPk), Decibels::gainToDecibels (std::sqrt (outRms / (double) jmax ((int64) 1, count))),
                 p.getLatencySamples(), bad ? "OUI" : "non");
    std::printf ("CompMix GR %.2f dB, LMix GR max %.2f dB, PreMix heat %.2f, sortie LUFS-S %.1f\n",
                 p.comp.grDb.load(), p.lim.grMax.load(), p.pre.heat.load(), p.outShortTerm.load());

    // chaque module seul : vérifie que le son passe et que le bypass fonctionne
    for (int m = 0; m < NineProcessor::kMods; ++m)
    {
        p.setValue (m, "power", 0.0f); run (0.3);
        p.setValue (m, "power", 1.0f);
    }

    auto* ed = dynamic_cast<NineEditor*> (p.createEditor());
    ed->setSize (ui::kW, ui::kH);
    for (int k = 0; k < 60; ++k) { run (0.02); MessageManager::getInstance()->runDispatchLoopUntil (20); }
    snap (*ed, dir.getChildFile ("509_60.png"));
    snap (*ed, dir.getChildFile ("509_60_x2.png"), 2.0f);

    p.setValue (NineProcessor::mComp, "power", 0.0f);
    for (int k = 0; k < 40; ++k) { run (0.02); MessageManager::getInstance()->runDispatchLoopUntil (20); }
    snap (*ed, dir.getChildFile ("509_compmix_off.png"));
    p.setValue (NineProcessor::mComp, "power", 1.0f);

    p.setOrder ({ 2, 0, 1, 3 });
    for (int k = 0; k < 10; ++k) { run (0.02); MessageManager::getInstance()->runDispatchLoopUntil (20); }
    snap (*ed, dir.getChildFile ("509_order.png"));
    p.setOrder ({ 0, 1, 2, 3 });

    ed->setSize (1555, (int) std::round (1555.0 * ui::kH / ui::kW));
    for (int k = 0; k < 10; ++k) { run (0.02); MessageManager::getInstance()->runDispatchLoopUntil (20); }
    snap (*ed, dir.getChildFile ("509_75.png"));

    // état : sauvegarde / rechargement
    MemoryBlock mb; p.getStateInformation (mb);
    NineProcessor p2; p2.setStateInformation (mb.getData(), (int) mb.getSize());
    std::printf ("etat : %d octets, preset relu \"%s\", DRIVE %.2f, LMix gain %.2f, bande QMix 3 %.2f dB\n", (int) mb.getSize(),
                 p2.presetName.toRawUTF8(), p2.value (NineProcessor::mPre, "input"), p2.value (NineProcessor::mLim, "gain"),
                 p2.value (NineProcessor::mEq, NineProcessor::eqId (2, "gain")));
    std::printf ("parametres exposes au DAW : %d\n", p.getParameters().size());
    delete ed;
    return bad ? 1 : 0;
}
