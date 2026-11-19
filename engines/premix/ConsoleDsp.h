#pragma once
#include <cmath>
#include <algorithm>

//==============================================================================
//  PreMix (NINE HANDS | DSP) : préampli de console
//
//  Interprétation de PreMix (sans mesure de console réelle), dans l'esprit de KONSOL
//  d'Analog Obsession : trois consoles « génériques » (Tube, Transistor, Op-Amp),
//  deux consoles de légende (Neve VR Legend, SSL 4000 G) et une console numérique.
//
//  Chaîne d'un canal :
//    INPUT -> étage préampli (non-linéarité propre à la console)
//          -> transformateur d'entrée (XFMR)
//          -> réponse propre à la console (liaisons, bande passante)
//          -> HPF -> LOW / HIGH (correcteurs en plateau, courbes de la console)
//          -> mode BUS : ampli de sommation + transformateur de sortie + diaphonie
//
//  Repère des niveaux : -18 dBFS = 0 VU = +4 dBu ; une console analogique écrête vers
//  +22 à +28 dBu, soit +0 à +6 dBFS : à niveau nominal la couleur est discrète, elle
//  monte franchement quand on pousse INPUT.
//
//  Toutes les non-linéarités tournent dans le domaine suréchantillonné (4x par défaut) ;
//  les filtres sont calculés à la fréquence réelle de traitement.
//==============================================================================
namespace pm
{
    constexpr double kPi = 3.14159265358979323846;

    //------------------------------------------------------------------ biquad (TDF2)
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
        bool isIdentity() const { return b0 == 1 && b1 == 0 && b2 == 0 && a1 == 0 && a2 == 0; }
        void set (double B0, double B1, double B2, double A0, double A1, double A2)
        {
            b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
        }
        static double w0 (double f, double fs) { return 2 * kPi * std::min (f, fs * 0.45) / fs; }
        void highPass (double f, double q, double fs)
        {
            const double w = w0 (f, fs), c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void peak (double f, double q, double db, double fs)
        {
            const double A = std::pow (10.0, db / 40.0), w = w0 (f, fs), c = std::cos (w), al = std::sin (w) / (2 * q);
            set (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
        }
        // plateaux RBJ ; q > 0,707 : léger creux / bosse de dépassement (courbes « bell-shelf » des consoles)
        void lowShelf (double f, double q, double db, double fs)
        {
            const double A = std::pow (10.0, db / 40.0), w = w0 (f, fs), c = std::cos (w), al = std::sin (w) / (2 * q);
            const double sq = 2 * std::sqrt (A) * al;
            set (A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
                 (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
        }
        void highShelf (double f, double q, double db, double fs)
        {
            const double A = std::pow (10.0, db / 40.0), w = w0 (f, fs), c = std::cos (w), al = std::sin (w) / (2 * q);
            const double sq = 2 * std::sqrt (A) * al;
            set (A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
                 (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
        }
    };

    // premier ordre (passe-haut / passe-bas), pour la pente à 18 dB/oct et les séparations
    struct OnePole
    {
        double a = 0, s[2] { 0, 0 };
        void set (double f, double fs) { a = 1.0 - std::exp (-2.0 * kPi * std::min (f, fs * 0.45) / fs); }
        void reset() { s[0] = s[1] = 0; }
        inline double lp (double x, int ch) { s[ch] += (x - s[ch]) * a; return s[ch]; }
        inline double hp (double x, int ch) { return x - lp (x, ch); }
    };

    //------------------------------------------------------------------ non-linéarités
    // tanh rapide : fraction continue de Lambert [9/8] (erreur < 4e-8 sur |x| < 4, soit -148 dB),
    // forme exacte par exponentielle au-delà ; 3 à 4 fois plus rapide que std::tanh
    inline double fastTanh (double x)
    {
        const double a = std::abs (x);
        if (a < 4.0)
        {
            const double x2 = x * x;
            const double n = x * (34459425.0 + x2 * (4729725.0 + x2 * (135135.0 + x2 * (990.0 + x2))));
            const double d = 34459425.0 + x2 * (16216200.0 + x2 * (945945.0 + x2 * (13860.0 + x2 * 45.0)));
            return n / d;
        }
        return std::copysign (1.0 - 2.0 / (std::exp (2.0 * a) + 1.0), x);
    }
    inline double logCosh (double x)       // primitive de tanh, sans débordement
    {
        const double a = std::abs (x);
        return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994530942;
    }

    inline double kneeClip (double z, double t, double k)
    {
        // linéaire jusqu'à t, puis arrondi tanh jusqu'au rail (1) : ampli op qui « touche » ses rails
        const double a = std::abs (z);
        if (a <= t) return z;
        return std::copysign (t + k * fastTanh ((a - t) / k), z);
    }
    inline double kneeClipPrim (double z, double t, double k)   // primitive (paire) de kneeClip
    {
        const double a = std::abs (z);
        if (a <= t) return 0.5 * a * a;
        return 0.5 * t * t + t * (a - t) + k * k * logCosh ((a - t) / k);
    }

    // Anticrénelage par primitive (ADAA du 1er ordre) appliqué au seul RÉSIDU f(z) - z :
    // le signal direct n'est ni retardé ni filtré (aucune perte d'aigu), seules les harmoniques
    // créées passent par la moyenne. Utilisé quand le suréchantillonnage est coupé.
    struct Adaa
    {
        double z1 = 0.0, R1 = 0.0;
        bool primed = false;
        void reset() { z1 = R1 = 0.0; primed = false; }
        template <typename Res, typename Prim>
        inline double residual (double z, Res res, Prim prim)
        {
            const double R = prim (z);
            if (! primed) { primed = true; z1 = z; R1 = R; return res (z); }
            const double d = z - z1;
            const double out = std::abs (d) > 1.0e-7 ? (R - R1) / d : res (0.5 * (z + z1));
            z1 = z; R1 = R;
            return out;
        }
    };

    // un étage d'ampli (un canal) : courbe de la console, marge et tolérances déjà appliquées
    struct Shaper
    {
        enum Type { linear = 0, biasedTanh, vcaKnee };
        int type = linear;
        double h = 1.0, inv = 1.0;                     // marge (et son inverse) en amplitude
        double b = 0.0, tb = 0.0, norm = 1.0, Lb = 0.0;  // lampe / transistor : tanh polarisée
        double t = 0.9, k = 0.1, a2 = 0.0;             // ampli op / VCA : genou + harmonique 2
        bool adaa = false;
        Adaa st;

        void setTanh (double headroom, double bias) { type = biasedTanh; h = headroom; inv = 1.0 / h; b = bias; tb = std::tanh (b); norm = 1.0 / (1.0 - tb * tb); Lb = logCosh (b); }
        void setKnee (double headroom, double knee, double h2) { type = vcaKnee; h = headroom; inv = 1.0 / h; t = knee; k = 1.0 - knee; a2 = h2; }
        void setLinear() { type = linear; }
        void reset() { st.reset(); }

        inline double process (double x)
        {
            if (type == linear) return x;
            double z = std::clamp (x * inv, -12.0, 12.0);
            if (type == biasedTanh)
            {
                if (! adaa) return (fastTanh (z + b) - tb) * norm * h;
                // résidu r(z) = f(z) - z ; primitive R(z) = norm (logcosh(z + b) - tb z) - z² / 2
                const double r = st.residual (z,
                    [this] (double u) { return (fastTanh (u + b) - tb) * norm - u; },
                    [this] (double u) { return norm * (logCosh (u + b) - Lb - tb * u) - 0.5 * u * u; });
                return (z + r) * h;
            }
            z += a2 * z * z;                            // VCA : harmonique 2 (presque la seule à niveau normal)
            if (! adaa) return kneeClip (z, t, k) * h;
            const double r = st.residual (z,
                [this] (double u) { return kneeClip (u, t, k) - u; },
                [this] (double u) { return kneeClipPrim (u, t, k) - 0.5 * u * u; });
            return (z + r) * h;
        }
    };

    //------------------------------------------------------------------ transformateur
    // Le fer sature selon le FLUX, intégrale de la tension : flux = passe-bas du 1er ordre à 20 Hz
    // (intégrateur à fuite), saturé symétriquement (harmonique 3 surtout). L'écart de flux est
    // redérivé (inverse exact de l'intégrateur) avant d'être rendu au signal : distorsion en 1 / f²,
    // comme un transformateur réel ; à bas niveau, transparence parfaite.
    // Bande passante : -3 dB vers 5 Hz, très léger adoucissement au-delà de 18 kHz.
    struct Transformer
    {
        static constexpr double kFlux = 2.1;   // même flux qu'avant à 40 Hz, nettement moins dans le médium
        OnePole flux;
        Biquad lfCut, hfSoft;
        bool hfOn = false;
        double Hiron = 1.0, inv[2] { 1.0, 1.0 };
        double ePrev[2] { 0.0, 0.0 }, invA = 1.0, leak = 0.0;
        bool adaa = false;
        Adaa st[2];
        void prepare (double fs, double ironHeadroom, double hfDb)
        {
            flux.set (20.0, fs);
            invA = 1.0 / flux.a; leak = 1.0 - flux.a;
            lfCut.highPass (5.0, 0.6, fs);
            hfOn = std::abs (hfDb) > 0.01;
            if (hfOn) hfSoft.highShelf (19000.0, 0.6, hfDb, fs); else hfSoft.setIdentity();
            Hiron = ironHeadroom; inv[0] = inv[1] = 1.0 / Hiron;
            reset();
        }
        void setDrive (int ch, double drive) { inv[ch] = drive / Hiron; }
        void reset() { flux.reset(); lfCut.reset(); hfSoft.reset(); st[0].reset(); st[1].reset(); ePrev[0] = ePrev[1] = 0.0; }
        inline double process (double x, int ch)
        {
            const double u = flux.lp (x, ch) * kFlux * inv[ch];           // flux normalisé à la marge du fer
            double e;                                                // excès de saturation (≤ 0 en valeur absolue)
            if (! adaa) e = fastTanh (u) - u;
            else e = st[ch].residual (u, [] (double v) { return fastTanh (v) - v; },
                                         [] (double v) { return logCosh (v) - 0.5 * v * v; });
            // tension = dérivée du flux : l'écart de flux repasse par l'inverse de l'intégrateur,
            // d'où une distorsion du fer qui suit la loi classique en 1 / f² (forte dans l'extrême grave,
            // négligeable dans le médium), en phase avec le flux comme dans un vrai transformateur
            const double d = (e - leak * ePrev[ch]) * invA;
            ePrev[ch] = e;
            double y = x + d / (kFlux * inv[ch]);
            y = lfCut.process (y, ch);
            return hfOn ? hfSoft.process (y, ch) : y;
        }
    };
    //------------------------------------------------------------------ modèles de console
    enum Model { tube = 0, transistor, opamp, neve, ssl, digital, numModels };
    inline const char* modelName (int m)
    {
        static const char* n[numModels] = { "Tube", "Transistor", "Op-Amp", "Neve VR Legend", "SSL 4000 G", "Digital" };
        return n[std::clamp (m, 0, numModels - 1)];
    }

    struct ModelSpec
    {
        int shaper;              // Shaper::Type
        double H, bias, knee, h2;
        double tolDrive, tolBias;   // écart entre canaux gauche / droit (composants)
        double iron, ironHf;        // marge du fer (flux à 0 dBFS vers 40 Hz) et adoucissement HF (dB à 19 kHz)
        double busDrive;            // l'ampli de sommation travaille un peu moins fort que le préampli
        // réponse de la console
        double hpF, hpQ;
        double lsF, lsQ, lsDb;      // plateau (ou bosse) grave
        double pkF, pkQ, pkDb;      // bosse de fer / présence
        double hsF, hsQ, hsDb;      // plateau aigu
        // correcteurs LOW / HIGH
        double eqLoF, eqLoQ, eqHiF, eqHiQ;
        int hpfOrder;               // 2 (12 dB/oct) ou 3 (18 dB/oct)
        double crosstalk;           // diaphonie du bus (linéaire, 0 = aucune)
    };

    inline const ModelSpec& spec (int m)
    {
        static const ModelSpec s[numModels] = {
            // TUBE : lampes très tôt dans la courbe (H2 franche), fer présent, aigus adoucis, grave plus rond
            { Shaper::biasedTanh, 1.00, 0.12, 0, 0,     1.03, 0.90,  1.60, -0.35, 0.80,
              12.0, 0.70,   60.0, 0.50, 0.50,   0, 0, 0,             14000.0, 0.50, -1.00,
              60.0, 0.50, 10000.0, 0.50,   2, 0.0040 },
            // TRANSISTOR : classe A discrète, H2 + H3 modérées, bas médium plein
            { Shaper::biasedTanh, 1.60, 0.08, 0, 0,     1.025, 0.92, 2.00, -0.25, 0.75,
              8.0, 0.70,    120.0, 0.60, 0.30,  0, 0, 0,             16000.0, 0.60, -0.40,
              100.0, 0.70, 10000.0, 0.70,  2, 0.0032 },
            // OP-AMP : propre jusqu'aux rails, puis écrêtage arrondi (harmoniques impaires)
            { Shaper::vcaKnee, 2.00, 0, 0.80, 0.0,      1.02, 1.0,   2.60, -0.15, 0.70,
              5.0, 0.70,    0, 0, 0,            0, 0, 0,             0, 0, 0,
              80.0, 0.707, 12000.0, 0.707, 2, 0.0025 },
            // NEVE VR LEGEND : entrée à transformateur, couleur dans le grave (fer), bosse vers 35 Hz,
            // aigus soyeux ; plateaux larges, le grave déborde un peu (creux / bosse)
            { Shaper::biasedTanh, 1.40, 0.06, 0, 0,     1.02, 0.92,  1.20, -0.50, 0.70,
              8.0, 0.60,    0, 0, 0,            35.0, 0.90, 0.60,    18000.0, 0.60, -0.50,
              60.0, 1.00, 12000.0, 0.60,   2, 0.0028 },
            // SSL 4000 G : amplis op 5534 + VCA (H2 dominante), grave serré, haut du spectre en avant ;
            // plateaux à dépassement (série G), HPF 18 dB/oct
            { Shaper::vcaKnee, 1.80, 0, 0.90, 0.029,    1.02, 0.95,  3.20, -0.10, 0.75,
              6.0, 0.70,    0, 0, 0,            0, 0, 0,             9000.0, 0.60, 0.35,
              100.0, 1.30, 8000.0, 1.10,   3, 0.0022 },
            // DIGITAL : console numérique en virgule flottante, transparente, sans diaphonie
            { Shaper::linear, 1.0, 0, 0, 0,             1.0, 1.0,    2.00, -0.25, 1.0,
              0, 0,         0, 0, 0,            0, 0, 0,             0, 0, 0,
              100.0, 0.707, 10000.0, 0.707, 2, 0.0 },
        };
        return s[std::clamp (m, 0, numModels - 1)];
    }

    //------------------------------------------------------------------ un canal de console (stéréo)
    struct Strip
    {
        int model = neve;
        bool bus = false, xfmr = true;
        double fs = 48000;
        Shaper pre[2], sum[2];                 // un étage par canal : tolérances gauche / droite précalculées
        Transformer xIn, xOut;
        OnePole couple;                        // liaison du préampli : retire le continu né de l'asymétrie avant le fer
        Biquad resp[4];                        // réponse de la console (liaisons, plateau, bosse, aigus)
        int nResp = 0;
        Biquad hpf2, eqLo, eqHi;
        OnePole hpf1, xtalk;
        Biquad busDc;
        bool hpf3 = false, nonLinear = true;
        double xtalkAmt = 0.0;
        float lastHpf = -1, lastLo = 1000, lastHi = 1000;
        bool hpfOn = false, loOn = false, hiOn = false;

        static void setStage (Shaper& s, const ModelSpec& S, double drive, double biasMul)
        {
            if (S.shaper == Shaper::biasedTanh) s.setTanh (S.H / drive, S.bias * biasMul);
            else if (S.shaper == Shaper::vcaKnee) s.setKnee (S.H / drive, S.knee, S.h2 * biasMul);
            else s.setLinear();
        }

        // adaa : anticrénelage par primitive (suréchantillonnage coupé)
        void configure (int m, bool busMode, bool xfmrOn, double sampleRate, bool adaa)
        {
            model = m; bus = busMode; xfmr = xfmrOn; fs = sampleRate;
            const auto& S = spec (m);
            nonLinear = S.shaper != Shaper::linear;
            for (int ch = 0; ch < 2; ++ch)
            {
                const double dr = ch == 0 ? 1.0 : S.tolDrive, bm = ch == 0 ? 1.0 : S.tolBias;
                setStage (pre[ch], S, dr, bm);
                setStage (sum[ch], S, dr * S.busDrive, bm);
                pre[ch].adaa = sum[ch].adaa = adaa;
            }
            xIn.prepare (fs, S.iron, S.ironHf);
            xOut.prepare (fs, S.iron * 1.2, S.ironHf * 0.6);
            xIn.setDrive (1, S.tolDrive);
            xIn.adaa = xOut.adaa = adaa;
            couple.set (3.5, fs);
            nResp = 0;
            if (S.hpF > 0) resp[nResp++].highPass (S.hpF, S.hpQ, fs);
            if (S.lsF > 0) resp[nResp++].lowShelf (S.lsF, S.lsQ, S.lsDb, fs);
            if (S.pkF > 0) resp[nResp++].peak (S.pkF, S.pkQ, S.pkDb, fs);
            if (S.hsF > 0) resp[nResp++].highShelf (S.hsF, S.hsQ, S.hsDb, fs);
            hpf3 = S.hpfOrder == 3;
            xtalkAmt = S.crosstalk;
            xtalk.set (2000.0, fs);
            busDc.highPass (5.0, 0.6, fs);
            lastHpf = -1; lastLo = lastHi = 1000;
            hpf2.setIdentity(); eqLo.setIdentity(); eqHi.setIdentity();
            hpfOn = loOn = hiOn = false;
            reset();
        }
        void reset()
        {
            xIn.reset(); xOut.reset(); couple.reset();
            for (auto& b : resp) b.reset();
            for (auto* b : { &hpf2, &eqLo, &eqHi, &busDc }) b->reset();
            for (int ch = 0; ch < 2; ++ch) { pre[ch].reset(); sum[ch].reset(); }
            hpf1.reset(); xtalk.reset();
        }
        // réglages (appelés une fois par bloc, valeurs déjà lissées)
        void setControls (float hpfHz, float loDb, float hiDb)
        {
            const auto& S = spec (model);
            if (std::abs (hpfHz - lastHpf) > 0.05f)
            {
                lastHpf = hpfHz;
                hpfOn = hpfHz > 20.5f;
                if (hpfOn)
                {
                    if (hpf3) { hpf2.highPass (hpfHz, 1.0, fs); hpf1.set (hpfHz, fs); }   // Butterworth 3e ordre
                    else hpf2.highPass (hpfHz, 0.7071, fs);
                }
            }
            if (std::abs (loDb - lastLo) > 0.005f)
            {
                lastLo = loDb; loOn = std::abs (loDb) > 0.01f;
                if (loOn) eqLo.lowShelf (S.eqLoF, S.eqLoQ, loDb, fs);
            }
            if (std::abs (hiDb - lastHi) > 0.005f)
            {
                lastHi = hiDb; hiOn = std::abs (hiDb) > 0.01f;
                if (hiOn) eqHi.highShelf (S.eqHiF, S.eqHiQ, hiDb, fs);
            }
        }

        // une trame stéréo (l, r), dans le domaine de traitement (suréchantillonné ou non)
        inline void process (double& l, double& r)
        {
            double v[2] = { l, r };
            for (int ch = 0; ch < 2; ++ch)
            {
                double y = v[ch];
                if (nonLinear) y = couple.hp (pre[ch].process (y), ch);
                if (xfmr) y = xIn.process (y, ch);
                for (int i = 0; i < nResp; ++i) y = resp[i].process (y, ch);
                if (hpfOn) { y = hpf2.process (y, ch); if (hpf3) y = hpf1.hp (y, ch); }
                if (loOn) y = eqLo.process (y, ch);
                if (hiOn) y = eqHi.process (y, ch);
                v[ch] = y;
            }
            if (bus)
            {
                // diaphonie capacitive du bus (monte avec la fréquence)
                if (xtalkAmt > 0.0)
                {
                    const double xl = xtalk.hp (v[0], 0) * xtalkAmt, xr = xtalk.hp (v[1], 1) * xtalkAmt;
                    v[0] += xr; v[1] += xl;
                }
                for (int ch = 0; ch < 2; ++ch)
                {
                    double y = sum[ch].process (v[ch]);
                    if (xfmr) y = xOut.process (y, ch);
                    else y = busDc.process (y, ch);                        // sans fer : liaison qui retire le continu
                    v[ch] = y;
                }
            }
            l = v[0]; r = v[1];
        }
    };
}
