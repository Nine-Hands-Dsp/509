#pragma once
#include <cmath>
#include <algorithm>

//==============================================================================
//  CompMix (NINE HANDS | DSP) : briques DSP
//   - Biquad (TDF2), filtres du détecteur (passe-haut, accentuation des aigus R37)
//   - OptoCell : cellule optique T4 du LA-2A (panneau électroluminescent + photorésistance)
//   - TubeStage : étages 12AX7 / 12BH7 + transformateur de sortie
//   - LR4 : séparation Linkwitz-Riley 24 dB/oct (mode multibande, phase minimale)
//==============================================================================
namespace cm
{
    constexpr double kPi = 3.14159265358979323846;

    //------------------------------------------------------------------ biquad
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1[2] { 0, 0 }, z2[2] { 0, 0 };
        void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
        inline double process (double x, int ch)
        {
            const double y = b0 * x + z1[ch];
            z1[ch] = b1 * x - a1 * y + z2[ch];
            z2[ch] = b2 * x - a2 * y;
            return y;
        }
        void setIdentity() { b0 = 1; b1 = b2 = a1 = a2 = 0; }
        void set (double B0, double B1, double B2, double A0, double A1, double A2)
        {
            b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
        }
        void lowPass (double f, double q, double fs)
        {
            const double w = 2 * kPi * std::min (f, fs * 0.49) / fs, c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void highPass (double f, double q, double fs)
        {
            const double w = 2 * kPi * std::min (f, fs * 0.49) / fs, c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void highShelf (double f, double db, double fs)
        {
            const double A = std::pow (10.0, db / 40.0), w = 2 * kPi * std::min (f, fs * 0.49) / fs;
            const double c = std::cos (w), s = std::sin (w), al = s / 2 * std::sqrt ((A + 1 / A) * (1 / 0.7071 - 1) + 2);
            const double sq = 2 * std::sqrt (A) * al;
            set (A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
                 (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
        }
    };

    //------------------------------------------------------------------ Linkwitz-Riley 4e ordre (2 Butterworth en cascade)
    struct LR4
    {
        Biquad lp[2], hp[2];
        void set (double f, double fs)
        {
            for (auto& b : lp) b.lowPass (f, 0.70710678, fs);
            for (auto& b : hp) b.highPass (f, 0.70710678, fs);
        }
        void reset() { for (auto& b : lp) b.reset(); for (auto& b : hp) b.reset(); }
        inline void split (double x, int ch, double& lo, double& hi)
        {
            lo = lp[1].process (lp[0].process (x, ch), ch);
            hi = hp[1].process (hp[0].process (x, ch), ch);
        }
        inline double allpass (double x, int ch)      // LP4 + HP4 = passe-tout (compensation de phase des autres bandes)
        {
            double lo, hi; split (x, ch, lo, hi); return lo + hi;
        }
    };

    //------------------------------------------------------------------ cellule optique T4
    // Le détecteur pilote un panneau électroluminescent ; une photorésistance (CdS) en face
    // forme un diviseur de tension avec l'entrée. Ce qui fait le son LA-2A :
    //  - attaque d'environ 10 ms, jamais instantanée (inertie du panneau et de la cellule) ;
    //  - relâchement en deux temps : environ la moitié en 40 à 80 ms, le reste en 0,5 à 5 s ;
    //  - mémoire : plus la cellule a été éclairée longtemps, plus la fin du relâchement est lente ;
    //  - courbe douce : la conductance de la cellule croît plus vite que la lumière (genou très large),
    //    environ 3:1 en Compress ; en Limit, sensibilité plus haute et courbe plus raide (environ 10:1 au-delà).
    constexpr double kCompExp = 2.5, kLimitExp = 6.0, kFastShare = 0.7;

    struct OptoCell
    {
        double fs = 48000;
        double light = 0, fast1 = 0, fast = 0, slow = 0, memory = 0;
        double aLightUp = 0, aLightDn = 0, aFastUp = 0, aFastDn = 0, aSlowUp = 0, aMemUp = 0, aMemDn = 0, invFs = 1.0 / 48000;

        static double coef (double seconds, double fs) { return 1.0 - std::exp (-1.0 / (seconds * fs)); }

        void prepare (double sampleRate)
        {
            fs = sampleRate;
            aLightUp = coef (0.0006, fs);   // panneau EL : montée quasi immédiate
            aLightDn = coef (0.0040, fs);   // rémanence courte du phosphore
            // photorésistance, partie rapide : deux pôles en cascade (attaque ~10 ms, premier temps du
            // relâchement ~60 ms) ; le second pôle filtre l'ondulation du redressement dans le grave
            aFastUp  = coef (0.0105, fs);
            aFastDn  = coef (0.0200, fs);
            aSlowUp  = coef (0.045, fs);
            aMemUp   = coef (2.5, fs);      // la mémoire se charge en quelques secondes d'éclairage
            aMemDn   = coef (12.0, fs);     // et se vide en une douzaine de secondes
            invFs = 1.0 / fs;
            reset();
        }
        void reset() { light = fast1 = fast = slow = memory = 0; }

        // drive : niveau du détecteur déjà multiplié par le gain de PEAK REDUCTION (redressé)
        // renvoie le gain linéaire du diviseur (<= 1)
        inline double process (double drive, bool limit)
        {
            // panneau électroluminescent
            const double d = limit ? drive * 1.9 : drive;
            light += (d - light) * (d > light ? aLightUp : aLightDn);
            // conductance visée : loi de puissance de la photorésistance (genou doux)
            const double l = std::max (0.0, light);
            const double target = l <= 0.0 ? 0.0 : std::exp ((limit ? kLimitExp : kCompExp) * std::log (l));
            // deux constantes de temps de la cellule CdS
            fast1 += (target - fast1) * (target > fast1 ? aFastUp : aFastDn);
            fast  += (fast1 - fast) * (fast1 > fast ? aFastUp : aFastDn);
            const double aSlowDn = invFs / (0.45 + 4.6 * memory);          // 0,45 s à ~5 s selon l'historique (pas d'exp par échantillon)
            slow += (target - slow) * (target > slow ? aSlowUp : aSlowDn);
            // mémoire : temps passé sous forte lumière
            const double exposure = std::min (1.0, target * 0.35);
            memory += (exposure - memory) * (exposure > memory ? aMemUp : aMemDn);
            const double c = kFastShare * fast + (1.0 - kFastShare) * slow;
            const double g = 1.0 / (1.0 + c);
            return g;
        }
    };

    //------------------------------------------------------------------ étages à lampes + transformateur
    // 12AX7 (gain) puis 12BH7 (sortie) : très linéaires à niveau normal, harmonique 2 qui monte
    // doucement avec le niveau, saturation douce et asymétrique quand on pousse le GAIN.
    constexpr double kDrive = 0.55;   // réserve des lampes : ~0,25 % de DHT à −12 dBFS (+10 dBm), saturation au-delà de 0 dBFS

    struct TubeStage
    {
        Biquad dcBlock, hfRoll;
        double fs = 48000;
        void prepare (double sampleRate)
        {
            fs = sampleRate;
            dcBlock.highPass (5.0, 0.7071, fs);             // condensateurs de liaison
            if (fs > 80000.0) hfRoll.lowPass (40000.0, 0.6, fs); else hfRoll.setIdentity();   // bande passante du transformateur (au-delà de l'audible)
            reset();
        }
        void reset() { dcBlock.reset(); hfRoll.reset(); }
        static inline double triode (double x)
        {
            // courbe asymétrique : grille qui conduit côté positif, coupure plus douce côté négatif
            const double bias = 0.10;
            const double k = 0.50;
            return (std::tanh (k * x + bias) - std::tanh (bias)) / (k * (1.0 - std::tanh (bias) * std::tanh (bias)));
        }
        inline double process (double x, int ch)
        {
            double y = triode (x * kDrive) / kDrive;
            y = dcBlock.process (y, ch);
            // fer du transformateur : légère saturation du grave à fort niveau
            y = y - 0.012 * y * y * y;
            return hfRoll.process (y, ch);
        }
    };

    //------------------------------------------------------------------ correspondances des réglages
    // PEAK REDUCTION (0..100) -> gain du détecteur (linéaire). 0 = aucune compression.
    inline double peakReductionGain (double pr)
    {
        if (pr <= 0.0) return 0.0;
        const double db = -22.0 + 0.78 * pr;            // 100 -> +56 dB de gain de détecteur
        const double fade = std::min (1.0, pr / 6.0);   // tout en bas : s'éteint en douceur
        return std::pow (10.0, db / 20.0) * fade;
    }
    // GAIN (0..100) -> dB de gain de sortie de l'étage à lampes ; 50 = 0 dB
    inline double gainDb (double g) { return (g - 50.0) * 0.6; }
    // HF (0..100) -> accentuation des aigus dans le détecteur (R37 « amélioré »)
    inline double hfEmphasisDb (double h) { return h * 0.12; }   // jusqu'à +12 dB
}
