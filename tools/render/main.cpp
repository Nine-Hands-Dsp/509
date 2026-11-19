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

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    const File dir = argc > 1 ? File (argv[1]) : File::getCurrentWorkingDirectory();
    const double fs = 48000.0; const int bs = 256;

    NineProcessor p;
    p.prepareToPlay (fs, bs);
    p.loadFactoryPreset (1);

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
