#include "PluginEditor.h"
#include <BinaryData.h>

using namespace juce;
using NineMenu::fnt;

namespace
{
    double nowS() { return Time::getMillisecondCounterHiRes() * 0.001; }

    String dbStr (float v, int dec = 1) { return (v > 0.0049f ? "+" : "") + String (v, dec) + " dB"; }
    String hzStr (float f)
    {
        if (f >= 10000.0f) return String (f / 1000.0f, 1) + " kHz";
        if (f >= 1000.0f)  return String (f / 1000.0f, 1) + " kHz";
        return String ((int) std::round (f)) + " Hz";
    }

    // dégradé CSS (angle en degrés, 135 = du haut gauche vers le bas droite)
    ColourGradient cssGrad (Rectangle<float> r, const std::vector<std::pair<float, Colour>>& stops, float deg = 135.0f)
    {
        const float a = degreesToRadians (deg);
        const Point<float> dir (std::sin (a), -std::cos (a));
        const float len = std::abs (r.getWidth() * std::sin (a)) + std::abs (r.getHeight() * std::cos (a));
        const auto c = r.getCentre();
        auto first = *stops.begin(), last = *(stops.end() - 1);
        ColourGradient g (first.second, c - dir * (len * 0.5f), last.second, c + dir * (len * 0.5f), false);
        for (auto& s : stops) if (s.first > 0.0f && s.first < 1.0f) g.addColour (s.first, s.second);
        return g;
    }

    void shadow (Graphics& g, const Path& p, Colour c, int radius, Point<int> off)
    {
        DropShadow (c, radius, off).drawForPath (g, p);
    }

    // texte espacé (letter-spacing en em)
    void spaced (Graphics& g, const Font& f, const String& t, Rectangle<float> r, Justification j)
    {
        g.setFont (f);
        g.drawText (t, r, j, false);
    }

    // VU d'Anode : graduations (dB VU -> angle de l'aiguille, degrés)
    constexpr int kVuTicks = 13;
    const float vuTickDb[kVuTicks]  = { -20.0f, -10.0f, -7.0f, -6.0f, -5.0f, -4.0f, -3.0f, -2.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f };
    const float vuTickDeg[kVuTicks] = { -37.60f, -29.20f, -24.40f, -17.70f, -11.20f, -6.00f, -0.80f, 5.40f, 10.90f, 15.90f, 22.10f, 32.60f, 43.50f };
    constexpr float vuRest = -44.0f;
    float vuAngle (float db)
    {
        if (db <= vuTickDb[0]) return jmax (vuRest, vuTickDeg[0] + (db - vuTickDb[0]) * 0.6f);
        for (int i = 0; i + 1 < kVuTicks; ++i)
            if (db <= vuTickDb[i + 1])
                return vuTickDeg[i] + (vuTickDeg[i + 1] - vuTickDeg[i]) * (db - vuTickDb[i]) / (vuTickDb[i + 1] - vuTickDb[i]);
        return jmin (48.0f, vuTickDeg[kVuTicks - 1] + (db - 3.0f) * 2.5f);
    }

    // définition des potards de chaque module : hero puis 4 petits
    struct KDef { const char* id; const char* label; bool bip; };
    const KDef kdefs[4][5] = {
        { { "input", "DRIVE", true }, { "low", "LOW", true }, { "high", "HIGH", true }, { "hpf", "HPF", false }, { "output", "OUTPUT", true } },
        { { "peak", "PEAK REDUCTION", false }, { "gain", "GAIN", false }, { "mix", "MIX", false }, { "hpf", "SC HPF", false }, { "output", "OUTPUT", true } },
        { { "gain", "GAIN", true }, { "freq", "FREQ", false }, { "q", "Q", false }, { "range", "DYN", true }, { "output", "OUTPUT", true } },
        { { "gain", "GAIN", false }, { "ceiling", "CEILING", false }, { "release", "RELEASE", false }, { "lookahead", "LOOKAHEAD", false }, { "linkTrans", "LINK", false } },
    };
    const Point<float> kHero { 125.0f, 401.5f };
    const Point<float> kSmall[4] = { { 69.5f, 558.5f }, { 180.5f, 558.5f }, { 69.5f, 676.5f }, { 180.5f, 676.5f } };
    const char* bandNames[4] = { "LOW", "L-MID", "H-MID", "HIGH" };
    const char* modSub[4] = { "CONSOLE PREAMP", "OPTO COMPRESSOR", "PARAMETRIC EQ", "BRICKWALL LIMITER" };
    const char* consoleShort[6] = { "TUBE", "TRANSISTOR", "OP-AMP", "VINTAGE", "CRISP", "DIGITAL" };
    const int limStyles[4] = { 0, 1, 3, 6 };     // CLEAN (Transparent), PUNCH, LOUD, MODERN
}

//==============================================================================
//  Potard
//==============================================================================
Knob::Knob (NineEditor& e, int m, String i, String l, bool b, bool bg)
    : module (m), id (std::move (i)), label (std::move (l)), bipolar (b), big (bg), ed (e) {}

RangedAudioParameter* Knob::param() const
{
    if (module < 0) return id == "trimIn" ? (RangedAudioParameter*) ed.proc.trimIn : (RangedAudioParameter*) ed.proc.trimOut;
    String pid = id;
    if (module == NineProcessor::mEq && id != "output") pid = NineProcessor::eqId (ed.proc.eqBand.load(), id.toRawUTF8());
    return ed.proc.param (module, pid);
}

bool Knob::isOff() const { return module >= 0 && ed.proc.value (module, "power") < 0.5f; }

Colour Knob::colour() const
{
    if (module < 0) return Colour (0xffc9ccd1);
    if (isOff()) return ui::off;
    if (module == NineProcessor::mEq) return ui::band[jlimit (0, 3, ed.proc.eqBand.load())];
    return ui::accent[module];
}

Point<float> Knob::centre() const
{
    const float s = ed.sc();
    return big ? Point<float> (70.0f * s, 70.0f * s) : Point<float> (48.0f * s, 44.5f * s);
}

float Knob::ring() const { return (big ? 57.5f : 32.5f) * ed.sc(); }

void Knob::paint (Graphics& g)
{
    auto* p = param();
    if (p == nullptr) return;
    const float s = ed.sc();
    const float norm = shown < 0.0f ? p->getValue() : shown;
    const float a0 = -2.356f, a1 = 2.356f;
    const auto c = centre();
    const bool off = isOff();
    const float alpha = off ? 0.62f : 1.0f;

    // graduations autour de l'anneau
    {
        const int n = big ? 11 : 9;
        const float rw = jlimit (2.0f * s, 4.2f * s, ring() * 0.075f);
        g.setColour (Colour (0xff6b717b).withMultipliedAlpha (alpha));
        for (int i = 0; i < n; ++i)
        {
            const float a = a0 + (a1 - a0) * (float) i / (float) (n - 1);
            const bool major = i == 0 || i == n / 2 || i == n - 1;
            const auto p0 = nhrack::polar (c, a, ring() + rw + 3.0f * s), p1 = nhrack::polar (c, a, ring() + rw + (major ? 8.0f : 6.0f) * s);
            g.drawLine (Line<float> (p0, p1), 1.2f * s);
        }
    }

    nhrack::Look k;
    k.c = c; k.ring = ring(); k.s = s;
    k.angle = a0 + (a1 - a0) * norm;
    k.from = bipolar ? 0.0f : a0;
    if (module == NineProcessor::mEq && id == "range"
        && ed.proc.value (module, NineProcessor::eqId (ed.proc.eqBand.load(), "dyn")) < 0.5f) k.from = k.angle;   // DYN coupé : pas d'arc
    k.glow = off ? 0.0f : ed.glow() * 1.3f;
    k.alpha = alpha;
    k.colour = colour();
    k.face = &ed.face;
    nhrack::paintKnob (g, k);

    // libellé et valeur
    const float ly = c.y + (big ? 74.5f : 48.5f) * s, vy = c.y + (big ? 90.5f : 62.5f) * s;
    String lab = label;
    if (module == NineProcessor::mEq && id == "gain") lab = String::fromUTF8 ("GAIN \xc2\xb7 ") + bandNames[jlimit (0, 3, ed.proc.eqBand.load())];
    g.setColour (ui::dim.withMultipliedAlpha (off ? 0.55f : 1.0f));
    spaced (g, ed.font (1, (big ? 11.0f : 10.0f) * s, 0.12f), lab,
            Rectangle<float> (0.0f, ly - 7.0f * s, (float) getWidth(), 14.0f * s), Justification::centred);
    if (format)
    {
        const String v = format (p->convertFrom0to1 (p->getValue()));
        if (v.isNotEmpty())
        {
            g.setColour (ui::text.withMultipliedAlpha (off ? 0.45f : 1.0f));
            spaced (g, ed.font (3, (big ? 13.0f : 11.0f) * s), v, Rectangle<float> (0.0f, vy - 8.0f * s, (float) getWidth(), 16.0f * s), Justification::centred);
        }
    }
}

void Knob::tick()
{
    auto* p = param();
    if (p == nullptr) return;
    const float v = p->getValue();
    if (shown < 0.0f) { shown = v; repaint(); return; }
    const float d = v - shown;
    if (std::abs (d) > 1.0e-4f)
    {
        shown += d * 0.55f;
        if (std::abs (v - shown) < 1.0e-4f) shown = v;
        repaint();
    }
}

void Knob::mouseDown (const MouseEvent& e)
{
    auto* p = param();
    if (p == nullptr) return;
    if (e.mods.isPopupMenu())
    {
        if (module >= 0) ed.showParamMenu (module, p->paramID, label);
        return;
    }
    ed.beginEdit();
    dragging = true; dragStart = p->getValue();
    p->beginChangeGesture();
    e.source.enableUnboundedMouseMovement (true);
}

void Knob::mouseDrag (const MouseEvent& e)
{
    auto* p = param();
    if (! dragging || p == nullptr) return;
    const float k = e.mods.isShiftDown() ? 0.0008f : 0.0045f;
    const float v = jlimit (0.0f, 1.0f, dragStart - (float) e.getDistanceFromDragStartY() * k / jmax (0.6f, ed.sc()));
    p->setValueNotifyingHost (v);
    if (onChange) onChange (p->convertFrom0to1 (v));
}

void Knob::mouseUp (const MouseEvent& e)
{
    auto* p = param();
    if (! dragging) return;
    dragging = false;
    if (p != nullptr) p->endChangeGesture();
    e.source.enableUnboundedMouseMovement (false);
}

void Knob::mouseDoubleClick (const MouseEvent&)
{
    auto* p = param();
    if (p == nullptr) return;
    ed.beginEdit();
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->getDefaultValue());
    p->endChangeGesture();
    if (onChange) onChange (p->convertFrom0to1 (p->getDefaultValue()));
}

void Knob::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    auto* p = param();
    if (p == nullptr) return;
    ed.beginEdit();
    const float step = (e.mods.isShiftDown() ? 0.005f : 0.03f) * (w.deltaY >= 0 ? 1.0f : -1.0f) * jmin (1.0f, std::abs (w.deltaY) * 4.0f);
    const float v = jlimit (0.0f, 1.0f, p->getValue() + step);
    p->beginChangeGesture(); p->setValueNotifyingHost (v); p->endChangeGesture();
    if (onChange) onChange (p->convertFrom0to1 (v));
}

//==============================================================================
//  Écrans
//==============================================================================
void Screen::tick()
{
    auto& p = ed.proc;
    const bool on = p.moduleOn (module);
    if (module == NineProcessor::mPre)
    {
        const float h = on ? p.pre.heat.load() : 0.0f;
        heat += (h - heat) * (h > heat ? 0.5f : 0.15f);
        const double sig = (on ? 1000.0 : 0.0) + std::round (heat * 400.0);
        if (sig != lastSig) { lastSig = sig; repaint(); }
    }
    else if (module == NineProcessor::mComp)
    {
        // balistique d'un galvanomètre (~300 ms, léger dépassement), comme Anode
        lamp += ((on ? 1.0f : 0.0f) - lamp) * (on ? 0.30f : 0.16f);
        const float gr = on ? jmax (0.0f, p.comp.grDb.load()) : 0.0f;
        const float tgt = on ? vuAngle (-gr) : vuRest;
        const float dt = 1.0f / 30.0f, wn = 2.0f * MathConstants<float>::pi * 2.1f, zeta = 0.78f;
        for (int k = 0; k < 4; ++k)
        {
            const float h = dt / 4.0f;
            const float acc = wn * wn * (tgt - needleDeg) - 2.0f * zeta * wn * vuVel;
            vuVel += acc * h; needleDeg += vuVel * h;
        }
        needleDeg = jlimit (vuRest, 48.0f, needleDeg);
        const double sig = std::round (needleDeg * 20.0) + 100000.0 * std::round (lamp * 200.0);
        if (sig != lastSig) { lastSig = sig; repaint(); }
    }
    else if (module == NineProcessor::mLim)
    {
        LmixProcessor::HistPoint tmp[512];
        const int n = p.lim.pullHistory (tmp, 512);
        const int cap = 240;
        if ((int) hist.size() != cap) { hist.assign ((size_t) cap, { -120.0f, -120.0f, 0.0f }); histPos = 0; }
        for (int i = 0; i < n; i += 4)                                  // 200 points/s -> 50 points/s (4,8 s à l'écran)
        {
            LmixProcessor::HistPoint q { -120.0f, -120.0f, 0.0f };
            for (int j = i; j < jmin (n, i + 4); ++j) { q.inDb = jmax (q.inDb, tmp[j].inDb); q.outDb = jmax (q.outDb, tmp[j].outDb); q.grDb = jmax (q.grDb, tmp[j].grDb); }
            hist[(size_t) histPos] = q; histPos = (histPos + 1) % cap;
        }
        const float gm = p.lim.grMax.load();
        if (n > 0 || gm != grMaxShown || (on ? 1.0 : 0.0) != lastSig) { grMaxShown = gm; lastSig = on ? 1.0 : 0.0; repaint(); }
    }
    else
    {
        // QMix : courbe statique, redessinée seulement quand un réglage de l'égaliseur change
        double sig = (on ? 1.0 : 0.0) + 7.0 * p.eqBand.load();
        int k = 1;
        for (auto* prm : p.eq.getParameters()) sig += (double) prm->getValue() * (double) (k++ * 31 % 997 + 1);
        if (sig != lastSig) { lastSig = sig; repaint(); }
    }
}

void Screen::paint (Graphics& g)
{
    const float s = ed.sc();
    const bool on = ed.proc.moduleOn (module);
    if (module != NineProcessor::mComp)
    {
        // écran enfoncé : fond, ombre intérieure, arête claire en haut à gauche
        const auto r = getLocalBounds().toFloat();
        g.setColour (module == NineProcessor::mLim ? Colour (0xff06080b) : Colour (0xff090a0c));
        g.fillRoundedRectangle (r, 7.0f * s);
        g.saveState();
        Path clip; clip.addRoundedRectangle (r, 7.0f * s);
        g.reduceClipRegion (clip);
        if (module == NineProcessor::mPre) paintPre (g, s);
        else if (module == NineProcessor::mEq) paintEq (g, s);
        else paintLim (g, s);
        // ombre intérieure (lumière à 45° en haut à gauche)
        g.setGradientFill (ColourGradient (Colours::black, 0, r.getY(), Colours::transparentBlack, 0, r.getY() + 16.0f * s, false));
        g.fillRect (r.withHeight (16.0f * s));
        g.setGradientFill (ColourGradient (Colours::black, r.getX(), 0, Colours::transparentBlack, r.getX() + 13.0f * s, 0, false));
        g.fillRect (r.withWidth (13.0f * s));
        if (! on) { g.setColour (Colours::black.withAlpha (0.45f)); g.fillRect (r); }
        g.restoreState();
        g.setColour (Colours::black);
        g.drawRoundedRectangle (r.reduced (0.5f), 7.0f * s, 1.2f);
    }
    else paintComp (g, s);
}

void Screen::paintPre (Graphics& g, float s)
{
    const Colour acc = ed.modColour (module);
    const Colour lab (0xff6f747c);
    const int model = jlimit (0, 5, (int) ed.proc.value (module, "model"));
    auto lf = ed.font (1, 9.0f * s, 0.16f);
    g.setColour (lab);
    spaced (g, lf, "CONSOLE", { 12 * s, 6 * s, 100 * s, 14 * s }, Justification::centredLeft);
    spaced (g, lf, String (model + 1) + " / 6", { 100 * s, 6 * s, 102 * s, 14 * s }, Justification::centredRight);
    // nom de la console, ambre lumineux
    const String nm = consoleShort[model];
    const auto nf = ed.font (3, (nm.length() > 8 ? 19.0f : 24.0f) * s, 0.04f);
    const auto nr = Rectangle<float> (0, 27 * s, 214 * s, 30 * s);
    for (int k = 3; k >= 1; --k)
    {
        g.setColour (acc.withAlpha (0.09f * ed.glow()));
        spaced (g, nf, nm, nr.translated (0, 0).expanded ((float) k * 1.2f * s, 0), Justification::centred);
    }
    g.setColour (acc);
    spaced (g, nf, nm, nr, Justification::centred);
    // index des six consoles
    static const char* dn[6] = { "TUBE", "TRANS", "OP", "VINTAGE", "CRISP", "DIGI" };
    const float x0 = 14.0f * s, w = 186.0f * s;
    for (int i = 0; i < 6; ++i)
    {
        const float cx = x0 + w * (0.06f + 0.176f * (float) i);
        const bool a = i == model;
        if (a)
        {
            g.setColour (acc.withAlpha (0.35f * ed.glow()));
            g.fillEllipse (Rectangle<float> (12 * s, 12 * s).withCentre ({ cx, 65 * s }));
        }
        g.setColour (a ? acc : Colour (0xff24272c));
        g.fillEllipse (Rectangle<float> (6 * s, 6 * s).withCentre ({ cx, 65 * s }));
        g.setColour (a ? acc : Colour (0xff5d626b));
        spaced (g, ed.font (1, 6.0f * s, 0.06f), dn[i], { cx - 20 * s, 70 * s, 40 * s, 9 * s }, Justification::centred);
    }
    // barre de saturation (18 segments qui grandissent)
    const int lit = (int) std::round (heat * 18.0f);
    const float bw = (190.0f - 17.0f * 2.0f) / 18.0f;
    for (int i = 0; i < 18; ++i)
    {
        const float hh = (6.0f + (float) i * 0.55f) * s;
        const auto br = Rectangle<float> ((12.0f + (float) i * (bw + 2.0f)) * s, (150.0f - 26.0f) * s - hh, bw * s, hh);
        if (i < lit)
        {
            if (i > lit - 4) { g.setColour (acc.withAlpha (0.35f * ed.glow())); g.fillRoundedRectangle (br.expanded (1.5f * s), 2.0f * s); }
            g.setColour (acc.withAlpha (0.35f + 0.65f * (float) i / 18.0f));
        }
        else g.setColour (Colour (0xff1c1e22));
        g.fillRoundedRectangle (br, 1.0f * s);
    }
    g.setColour (lab);
    spaced (g, lf, "SATURATION", { 12 * s, 129 * s, 120 * s, 13 * s }, Justification::centredLeft);
    g.setColour (Colour (0xffc9ccd1));
    spaced (g, ed.font (3, 10.0f * s), dbStr (ed.proc.value (module, "input")), { 100 * s, 128 * s, 102 * s, 14 * s }, Justification::centredRight);
}

void Screen::paintComp (Graphics& g, float s)
{
    // VU d'Anode : cadran, éclairage, aiguille, mécanique devant l'aiguille
    const float d = 150.0f * s;
    const auto vr = Rectangle<float> (d, d).withCentre ({ (float) getWidth() * 0.5f, (float) getHeight() * 0.5f });
    const int pad = (int) std::ceil (28.0f * s);
    if (! vuBase.isValid() || vuBaseW != getWidth())
    {
        vuBaseW = getWidth();
        vuBase = Image (Image::ARGB, (int) std::ceil (d) + 2 * pad, (int) std::ceil (d) + 2 * pad, true);
        Graphics bg (vuBase);
        const auto lr = Rectangle<float> (d, d).translated ((float) pad, (float) pad);
        // ombre courte et proche du boîtier : la silhouette du VU reste ronde
        Path halo; halo.addEllipse (lr.expanded (6.0f * s));
        shadow (bg, halo, Colours::black.withAlpha (0.75f), (int) (14 * s), { (int) (4 * s), (int) (5 * s) });
        shadow (bg, halo, Colours::black.withAlpha (0.9f), (int) (5 * s), { (int) (2 * s), (int) (2 * s) });
        bg.setColour (Colours::black.withAlpha (0.95f));
        bg.fillPath (halo);
        bg.setImageResamplingQuality (Graphics::highResamplingQuality);
        bg.drawImage (ed.vuDark, lr);
    }
    g.drawImageAt (vuBase, (int) std::round (vr.getX()) - pad, (int) std::round (vr.getY()) - pad);
    g.setImageResamplingQuality (Graphics::highResamplingQuality);
    if (lamp > 0.003f) { g.setOpacity (lamp); g.drawImage (ed.vuLit, vr); g.setOpacity (1.0f); }
    // aiguille (géométrie du VU d'Anode, image de 380 px)
    {
        const float k = d / 380.0f;
        const Point<float> pv (vr.getX() + 190.18f * k, vr.getY() + 244.22f * k);
        const float len = 157.42f * k, w = 3.18f * k;
        const float a = degreesToRadians (needleDeg);
        const Point<float> dir (std::sin (a), -std::cos (a)), nrm (-dir.y, dir.x);
        const auto tip = pv + dir * len;
        Path p;
        p.startNewSubPath (pv + nrm * (w * 0.675f));
        p.lineTo (tip + nrm * (w * 0.275f));
        p.lineTo (tip - nrm * (w * 0.275f));
        p.lineTo (pv - nrm * (w * 0.675f));
        p.closeSubPath();
        g.setColour (Colours::black.withAlpha (0.20f));
        g.fillPath (p, AffineTransform::translation (2.4f * k, 4.8f * k));
        g.setColour (Colour (0xff100c09));
        g.fillPath (p);
    }
    g.drawImage (ed.mechOff, vr);
    if (lamp > 0.003f) { g.setOpacity (lamp); g.drawImage (ed.mechOn, vr); g.setOpacity (1.0f); }
}

float  Screen::eqX (double f) const { return (float) (getWidth() * std::log (f / 20.0) / std::log (1000.0)); }
double Screen::eqF (float x) const  { return 20.0 * std::pow (1000.0, (double) x / jmax (1, getWidth())); }
float  Screen::eqY (double db) const
{
    const float top = 8.0f * ed.sc(), bot = (float) getHeight() - 8.0f * ed.sc();
    return (float) ((top + bot) * 0.5 - db / 12.0 * (bot - top) * 0.5);
}

// réponse d'une bande (RBJ), assez fidèle pour l'affichage
double Screen::bandDb (int b, double f) const
{
    auto& p = ed.proc;
    if (p.value (NineProcessor::mEq, NineProcessor::eqId (b, "on")) < 0.5f) return 0.0;
    const int type = (int) p.value (NineProcessor::mEq, NineProcessor::eqId (b, "type"));
    const double f0 = p.value (NineProcessor::mEq, NineProcessor::eqId (b, "freq"));
    const double gain = p.value (NineProcessor::mEq, NineProcessor::eqId (b, "gain"));
    const double q = jmax (0.05, (double) p.value (NineProcessor::mEq, NineProcessor::eqId (b, "q")));
    const double fs = 96000.0, w0 = 2.0 * MathConstants<double>::pi * f0 / fs, A = std::pow (10.0, gain / 40.0);
    const double cw = std::cos (w0), sw = std::sin (w0), al = sw / (2.0 * q);
    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    if (type == qmix::lowShelf || type == qmix::highShelf)
    {
        const double sq = 2.0 * std::sqrt (A) * al, sg = type == qmix::lowShelf ? 1.0 : -1.0;
        b0 = A * ((A + 1) - sg * (A - 1) * cw + sq); b1 = sg * 2 * A * ((A - 1) - sg * (A + 1) * cw); b2 = A * ((A + 1) - sg * (A - 1) * cw - sq);
        a0 = (A + 1) + sg * (A - 1) * cw + sq;       a1 = -sg * 2 * ((A - 1) + sg * (A + 1) * cw);   a2 = (A + 1) + sg * (A - 1) * cw - sq;
    }
    else
    {
        b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A;
    }
    const double w = 2.0 * MathConstants<double>::pi * f / fs;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
    const auto h = (b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2);
    return 20.0 * std::log10 (jmax (1.0e-9, std::abs (h)));
}

void Screen::paintEq (Graphics& g, float s)
{
    auto& p = ed.proc;
    const float W = (float) getWidth(), H = (float) getHeight();
    const int sel = p.eqBand.load();
    const bool on = p.moduleOn (module);
    // grille
    g.setColour (Colour (0xff141a21));
    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 }) g.drawVerticalLine ((int) eqX (f), 0.0f, H);
    g.setColour (Colour (0xff10151b));
    for (int db : { -9, -6, -3, 3, 6, 9 }) g.drawHorizontalLine ((int) eqY (db), 0.0f, W);
    const float y0 = eqY (0.0);
    g.setColour (Colour (0xff2a313b));
    g.drawHorizontalLine ((int) y0, 0.0f, W);

    const int N = 140;
    std::vector<float> xs ((size_t) N);
    for (int i = 0; i < N; ++i) xs[(size_t) i] = W * (float) i / (float) (N - 1);
    std::vector<double> tot ((size_t) N, 0.0);
    for (int b = 0; b < 4; ++b)
    {
        Path fill, line;
        for (int i = 0; i < N; ++i)
        {
            const double db = bandDb (b, eqF (xs[(size_t) i]));
            tot[(size_t) i] += db;
            const float y = eqY (db);
            if (i == 0) { fill.startNewSubPath (xs[0], y0); fill.lineTo (xs[0], y); line.startNewSubPath (xs[0], y); }
            else { fill.lineTo (xs[(size_t) i], y); line.lineTo (xs[(size_t) i], y); }
        }
        fill.lineTo (W, y0); fill.closeSubPath();
        const Colour c = on ? ui::band[b] : ui::off;
        g.setColour (c.withAlpha (b == sel ? 0.20f : 0.07f));
        g.fillPath (fill);
        if (b == sel) { g.setColour (c.withAlpha (0.75f)); g.strokePath (line, PathStrokeType (1.3f * s)); }
    }
    Path total;
    for (int i = 0; i < N; ++i)
    {
        const float y = eqY (tot[(size_t) i]);
        if (i == 0) total.startNewSubPath (xs[0], y); else total.lineTo (xs[(size_t) i], y);
    }
    if (on)
    {
        g.setColour (Colour (0xff4fc3f7).withAlpha (0.05f * ed.glow() * 1.4f)); g.strokePath (total, PathStrokeType (10.0f * s, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (Colour (0xff4fc3f7).withAlpha (0.09f * ed.glow() * 1.4f)); g.strokePath (total, PathStrokeType (5.5f * s, PathStrokeType::curved, PathStrokeType::rounded));
    }
    g.setColour (on ? Colour (0xffeaf4ff) : Colour (0xff6c7480));
    g.strokePath (total, PathStrokeType (2.0f * s, PathStrokeType::curved, PathStrokeType::rounded));

    // points numérotés
    for (int b = 0; b < 4; ++b)
    {
        const double f0 = p.value (module, NineProcessor::eqId (b, "freq"));
        double sum = 0.0;
        for (int k = 0; k < 4; ++k) sum += bandDb (k, f0);
        const Point<float> np (eqX (f0), eqY (sum));
        const float rr = (b == sel ? 7.0f : 6.0f) * s;
        const Colour c = on ? ui::band[b] : ui::off;
        if (on)
        {
            ColourGradient halo (c.withAlpha ((b == sel ? 0.45f : 0.22f) * ed.glow()), np.x, np.y, c.withAlpha (0.0f), np.x + rr * 3.2f, np.y, true);
            g.setGradientFill (halo);
            g.fillEllipse (Rectangle<float> (rr * 6.4f, rr * 6.4f).withCentre (np));
        }
        g.setColour (Colours::black.withAlpha (0.6f));
        g.fillEllipse (Rectangle<float> (rr * 2 + 2 * s, rr * 2 + 2 * s).withCentre (np.translated (0.8f * s, 1.0f * s)));
        ColourGradient fc (c.brighter (0.35f), np.x - rr * 0.6f, np.y - rr * 0.6f, c.darker (0.25f), np.x + rr * 0.7f, np.y + rr * 0.7f, false);
        g.setGradientFill (fc);
        g.fillEllipse (Rectangle<float> (rr * 2, rr * 2).withCentre (np));
        if (b == sel) { g.setColour (Colours::white); g.drawEllipse (Rectangle<float> (rr * 2 + 4 * s, rr * 2 + 4 * s).withCentre (np), 1.6f * s); }
        g.setColour (Colour (0xff0b0d10));
        spaced (g, ed.font (2, 8.0f * s), String (b + 1), Rectangle<float> (rr * 2, rr * 2).withCentre (np), Justification::centred);
    }
    // caractère de console et bulle de la bande choisie
    static const char* fl[3] = { "CLEAN", "CRISP", "VINTAGE" };
    g.setColour (Colour (0xff6f747c));
    spaced (g, ed.font (1, 9.0f * s, 0.16f), fl[jlimit (0, 2, p.eq.analogFlavour.load())], { 10 * s, 4 * s, 120 * s, 14 * s }, Justification::centredLeft);
    {
        const double f0 = p.value (module, NineProcessor::eqId (sel, "freq"));
        const float gn = p.value (module, NineProcessor::eqId (sel, "gain"));
        const String t = hzStr ((float) f0) + "  " + dbStr (gn);
        const auto f = ed.font (3, 8.5f * s);
        const float tw = GlyphArrangement::getStringWidth (f, t) + 12.0f * s;
        double sum = 0.0; for (int k = 0; k < 4; ++k) sum += bandDb (k, f0);
        auto br = Rectangle<float> (tw, 15.0f * s).withCentre ({ eqX (f0), eqY (sum) - 22.0f * s });
        br.setX (jlimit (4.0f * s, W - tw - 4.0f * s, br.getX()));
        br.setY (jmax (20.0f * s, br.getY()));
        g.setColour (Colour (0xeb090b0f));
        g.fillRoundedRectangle (br, 5.0f * s);
        g.setColour ((on ? ui::band[sel] : ui::off).withAlpha (0.6f));
        g.drawRoundedRectangle (br.reduced (0.5f), 5.0f * s, 1.0f);
        g.setColour (Colour (0xffeef2f6));
        spaced (g, f, t, br, Justification::centred);
    }
}

void Screen::paintLim (Graphics& g, float s)
{
    const Colour A = ed.modColour (module), AH = ed.proc.moduleOn (module) ? Colour (0xffff7375) : ui::off.brighter (0.3f);
    const float W = (float) getWidth(), H = (float) getHeight();
    const float x0 = 4 * s, plotR = W - 26 * s, top = 30 * s, yb = H - 18 * s;
    auto yOf = [&] (float db) { return top + jlimit (0.0f, 1.0f, -db / 24.0f) * (yb - top); };
    // grille et graduations
    g.setFont (ed.font (0, 6.5f * s));
    for (int db : { 0, -6, -12, -18, -24 })
    {
        g.setColour (Colour (0xff141a21)); g.drawHorizontalLine ((int) yOf ((float) db), x0, plotR);
        g.setColour (Colour (0xff5d6675)); g.drawText (String (db), Rectangle<float> (plotR + 3 * s, yOf ((float) db) - 5 * s, 22 * s, 10 * s), Justification::centredLeft);
    }
    for (float x = x0 + 31 * s; x < plotR; x += 31 * s) { g.setColour (Colour (0xff141a21)); g.drawVerticalLine ((int) x, yOf (0.0f), yb); }

    const int n = (int) hist.size();
    if (n > 1)
    {
        Path pin, pout, lout, pgr, lgr;
        const float grTop = 2 * s, grK = 3.0f * s;
        pin.startNewSubPath (x0, yb); pout.startNewSubPath (x0, yb); pgr.startNewSubPath (x0, grTop);
        for (int i = 0; i < n; ++i)
        {
            const auto& q = hist[(size_t) ((histPos + i) % n)];
            const float x = x0 + (plotR - x0) * (float) i / (float) (n - 1);
            pin.lineTo (x, jmin (yb, yOf (jmin (q.inDb, 2.0f))));
            const float yo = jmin (yb, yOf (q.outDb));
            pout.lineTo (x, yo);
            if (i == 0) lout.startNewSubPath (x, yo); else lout.lineTo (x, yo);
            const float yg = grTop + jmin (q.grDb, 14.0f) * grK;
            pgr.lineTo (x, yg);
            if (i == 0) lgr.startNewSubPath (x, yg); else lgr.lineTo (x, yg);
        }
        pin.lineTo (plotR, yb); pin.closeSubPath();
        pout.lineTo (plotR, yb); pout.closeSubPath();
        pgr.lineTo (plotR, grTop); pgr.closeSubPath();
        g.setGradientFill (ColourGradient (Colour (0x666b7483), 0, yOf (0), Colour (0x105d6675), 0, yb, false));
        g.fillPath (pin);
        ColourGradient go (Colour (0xaad7dee8), 0, yOf (0), Colour (0x128d96a4), 0, yb, false);
        go.addColour (0.45, Colour (0x558d96a4));
        g.setGradientFill (go); g.fillPath (pout);
        g.setColour (Colour (0xffeef3f8)); g.strokePath (lout, PathStrokeType (1.0f * s));
        // plafond
        {
            const float yc = yOf (ed.proc.value (module, "ceiling"));
            Path pl, dl; pl.startNewSubPath (x0, yc); pl.lineTo (plotR, yc);
            const float dsh[2] = { 3.5f * s, 3.0f * s };
            PathStrokeType (1.2f * s).createDashedStroke (dl, pl, dsh, 2);
            g.setColour (A.withAlpha (0.8f)); g.fillPath (dl);
        }
        g.setGradientFill (ColourGradient (A.withAlpha (0.88f), 0, grTop, A.withAlpha (0.19f), 0, grTop + 30 * s, false));
        g.fillPath (pgr);
        g.setColour (A.withAlpha (0.22f * ed.glow())); g.strokePath (lgr, PathStrokeType (3.5f * s));
        g.setColour (AH); g.strokePath (lgr, PathStrokeType (1.2f * s));
        g.setGradientFill (ColourGradient (Colour (0x0006080b), plotR - 24 * s, 0, Colour (0xff06080b), plotR, 0, false));
        g.fillRect (Rectangle<float> (plotR - 24 * s, 0, 24 * s, H));
    }
    // maximum de réduction
    {
        const String t = String (-grMaxShown, 1);
        const auto f = ed.font (3, 10.0f * s), fu = ed.font (3, 7.0f * s);
        const float tw = GlyphArrangement::getStringWidth (f, t), uw = GlyphArrangement::getStringWidth (fu, " dB MAX");
        const auto r = Rectangle<float> (W - 30 * s - tw - uw - 10 * s, 22 * s, tw + uw + 10 * s, 13 * s);
        g.setColour (Colour (0xd906080b)); g.fillRoundedRectangle (r, 4 * s);
        g.setColour (AH);
        g.setFont (f); g.drawText (t, r.withTrimmedLeft (5 * s).withWidth (tw), Justification::centredLeft);
        g.setColour (Colour (0xff8d96a4));
        g.setFont (fu); g.drawText (" dB MAX", r.withTrimmedLeft (5 * s + tw), Justification::centredLeft);
    }
    // légende
    {
        float x = 8 * s; const float y = H - 9 * s;
        const auto lf = ed.font (2, 6.5f * s, 0.14f);
        Path d; d.startNewSubPath (x, y); d.lineTo (x + 10 * s, y);
        Path dd; const float dsh[2] = { 3 * s, 2 * s }; PathStrokeType (1.3f * s).createDashedStroke (dd, d, dsh, 2);
        g.setColour (A); g.fillPath (dd);
        const String ct = "CEILING " + String (ed.proc.value (module, "ceiling"), 1) + (ed.proc.value (module, "truePeak") > 0.5f ? " dBTP" : " dBFS");
        g.setFont (lf); g.drawText (ct, Rectangle<float> (x + 14 * s, y - 5 * s, 110 * s, 10 * s), Justification::centredLeft);
        x += 14 * s + GlyphArrangement::getStringWidth (lf, ct) + 8 * s;
        const std::pair<const char*, Colour> it[3] = { { "GR", A }, { "OUT", Colour (0xffd7dee8) }, { "IN", Colour (0xff5d6675) } };
        for (auto& [t, c] : it)
        {
            g.setColour (c); g.fillRoundedRectangle (Rectangle<float> (x, y - 2 * s, 6 * s, 4 * s), 1 * s);
            g.setColour (Colour (0xffc9d0d9));
            g.drawText (t, Rectangle<float> (x + 9 * s, y - 5 * s, 30 * s, 10 * s), Justification::centredLeft);
            x += 9 * s + GlyphArrangement::getStringWidth (lf, t) + 8 * s;
        }
    }
}

void Screen::mouseDown (const MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { ed.mouseDown (e.getEventRelativeTo (&ed)); return; }
    if (module == NineProcessor::mPre)                       // clic : console suivante
    {
        ed.beginEdit();
        const int m = (int) ed.proc.value (module, "model");
        ed.proc.setValue (module, "model", (float) ((m + (e.x < getWidth() / 2 ? 5 : 1)) % 6));
        return;
    }
    if (module == NineProcessor::mLim) { ed.proc.lim.resetMeters = true; return; }
    if (module != NineProcessor::mEq) return;
    // QMix : clic sur un point -> bande choisie ; glisser -> fréquence / gain
    int best = -1; float bd = 1.0e9f;
    for (int b = 0; b < 4; ++b)
    {
        const double f0 = ed.proc.value (module, NineProcessor::eqId (b, "freq"));
        double sum = 0.0; for (int k = 0; k < 4; ++k) sum += bandDb (k, f0);
        const float d = e.position.getDistanceFrom ({ eqX (f0), eqY (sum) });
        if (d < bd) { bd = d; best = b; }
    }
    if (best >= 0 && bd < 18.0f * ed.sc())
    {
        ed.proc.eqBand = best;
        dragBand = best;
        ed.beginEdit();
        for (auto* w : { "freq", "gain" }) if (auto* p = ed.proc.param (module, NineProcessor::eqId (best, w))) p->beginChangeGesture();
    }
}

void Screen::mouseDrag (const MouseEvent& e)
{
    if (module != NineProcessor::mEq || dragBand < 0) return;
    auto* pf = ed.proc.param (module, NineProcessor::eqId (dragBand, "freq"));
    auto* pg = ed.proc.param (module, NineProcessor::eqId (dragBand, "gain"));
    if (pf != nullptr) pf->setValueNotifyingHost (pf->convertTo0to1 ((float) jlimit (20.0, 20000.0, eqF (e.position.x))));
    if (pg != nullptr)
    {
        const float top = 8.0f * ed.sc(), bot = (float) getHeight() - 8.0f * ed.sc();
        const float db = (float) ((top + bot) * 0.5 - e.position.y) / ((bot - top) * 0.5f) * 12.0f;
        pg->setValueNotifyingHost (pg->convertTo0to1 (jlimit (-12.0f, 12.0f, db)));
    }
}

void Screen::mouseUp (const MouseEvent&)
{
    if (dragBand >= 0)
        for (auto* w : { "freq", "gain" }) if (auto* p = ed.proc.param (module, NineProcessor::eqId (dragBand, w))) p->endChangeGesture();
    dragBand = -1;
}

//==============================================================================
//  Vumètres d'entrée / de sortie (façon LMix)
//==============================================================================
void MeterCol::tick()
{
    auto& p = ed.proc;
    const double t = nowS();
    for (int c = 0; c < 2; ++c)
    {
        const float pk = (isOut ? p.outPeak[c] : p.inPeak[c]).exchange (0.0f);
        const float db = Decibels::gainToDecibels (pk, -100.0f);
        lv[c] = db > lv[c] ? db : jmax (db, lv[c] - 1.6f);                // retombée ~48 dB/s
        if (db >= hold[c] || t - holdT[c] > 1.5) { hold[c] = jmax (db, hold[c] - (t - holdT[c] > 1.5 ? 1.2f : 0.0f)); if (db >= hold[c]) holdT[c] = t; }
        if (db > peakHold || t - peakT > 3.0) { if (db > peakHold) { peakHold = db; peakT = t; } else peakHold = jmax (db, peakHold - 0.5f); }
    }
    const float ro = isOut ? p.outShortTerm.load() : peakHold;
    const double sig = std::round (lv[0] * 4) + 1e3 * std::round (lv[1] * 4) + 1e6 * std::round (hold[0] * 4) + 1e9 * std::round (hold[1] * 4) + 1e12 * std::round (ro * 10);
    readout = ro;
    if (sig != lastSig) { lastSig = sig; repaint(); }
}

void MeterCol::paint (Graphics& g)
{
    const float s = ed.sc();
    const auto r = getLocalBounds().toFloat();
    // panneau enfoncé
    g.setGradientFill (ColourGradient (Colour (0xff0b0e12), 0, 0, Colour (0xff090b0f), 0, r.getHeight(), false));
    g.fillRoundedRectangle (r, 7 * s);
    g.setColour (Colour (0xff1d232c)); g.drawRoundedRectangle (r.reduced (0.5f), 7 * s, 1.0f);
    g.setGradientFill (ColourGradient (Colours::black, 0, 0, Colours::transparentBlack, 0, 10 * s, false)); g.fillRect (r.withHeight (10 * s));
    g.setGradientFill (ColourGradient (Colours::black, 0, 0, Colours::transparentBlack, 8 * s, 0, false)); g.fillRect (r.withWidth (8 * s));
    g.setColour (Colours::white.withAlpha (0.10f));
    g.drawLine (6 * s, r.getBottom() - 0.6f, r.getRight() - 6 * s, r.getBottom() - 0.6f, 1.0f);
    g.drawLine (r.getRight() - 0.6f, 6 * s, r.getRight() - 0.6f, r.getBottom() - 6 * s, 1.0f);

    const float bx[2] = { isOut ? 28.0f : 6.0f, isOut ? 40.0f : 18.0f };      // dans le panneau (55 x 547)
    const float top = 18 * s, H = 484 * s, bw = 9 * s;
    auto yDb = [&] (float db) { return top + jlimit (0.0f, 1.0f, -db / 60.0f) * H; };
    for (int c = 0; c < 2; ++c)
    {
        const auto br = Rectangle<float> (bx[c] * s, top, bw, H);
        // voyant d'écrêtage
        const bool clip = (isOut ? ed.proc.outClip : ed.proc.inClip).load();
        const auto cr = Rectangle<float> (bx[c] * s, 8 * s, bw, 4 * s);
        if (clip) { g.setColour (Colour (0xffff4b4e).withAlpha (0.4f * ed.glow())); g.fillRoundedRectangle (cr.expanded (2 * s), 2 * s); }
        g.setColour (clip ? Colour (0xffff4b4e) : Colour (0xff3a1416)); g.fillRoundedRectangle (cr, 1 * s);
        // barre
        g.setColour (Colour (0xff050608)); g.fillRoundedRectangle (br, 2 * s);
        if (lv[c] > -60.0f)
        {
            ColourGradient cg (Colour (0xffff4b4e), 0, top, Colour (0xff2f6f6a), 0, top + H, false);
            cg.addColour (0.1, Colour (0xffe8c45a)); cg.addColour (0.3, Colour (0xff3fbf9f));
            g.setGradientFill (cg);
            g.fillRect (br.withTop (yDb (lv[c])).reduced (1.0f, 0.0f).withTrimmedBottom (1.0f));
        }
        g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.10f), br.getX(), 0, Colours::black.withAlpha (0.25f), br.getRight(), 0, false));
        g.fillRect (br);
        g.setColour (Colour (0xff1d232c)); g.drawRoundedRectangle (br, 2 * s, 1.0f);
        if (hold[c] > -60.0f) { g.setColour (Colours::white.withAlpha (0.85f)); g.fillRect (Rectangle<float> (br.getX() + 1, yDb (hold[c]) - 0.6f * s, bw - 2, 1.2f * s)); }
    }
    // plafond de LMix sur la sortie
    if (isOut && ed.proc.moduleOn (NineProcessor::mLim))
    {
        const float yc = yDb (ed.proc.value (NineProcessor::mLim, "ceiling"));
        g.setColour (Colour (0xffff4b4e).withAlpha (0.35f * ed.glow())); g.fillRect (Rectangle<float> ((bx[0] - 2) * s, yc - 2 * s, 25 * s, 4 * s));
        g.setColour (Colour (0xffff4b4e)); g.fillRect (Rectangle<float> ((bx[0] - 2) * s, yc - 0.7f * s, 25 * s, 1.4f * s));
    }
    // graduations
    g.setFont (ed.font (0, 7.0f * s));
    for (int db : { 0, -6, -12, -18, -24, -36, -48, -60 })
    {
        const float y = yDb ((float) db);
        g.setColour (Colour (0xff3a414c));
        const float tx = isOut ? 26 * s : 29 * s;
        g.fillRect (Rectangle<float> (isOut ? tx - 3 * s : tx, y - 0.5f * s, 3 * s, 1 * s));
        g.setColour (Colour (0xff5d6675));
        if (isOut) g.drawText (String (db), Rectangle<float> (2 * s, y - 5 * s, 21 * s, 10 * s), Justification::centredRight);
        else       g.drawText (String (db), Rectangle<float> (34 * s, y - 5 * s, 20 * s, 10 * s), Justification::centredLeft);
    }
    // valeur
    const auto rr = Rectangle<float> (6 * s, 510 * s, 43 * s, 29 * s);
    g.setColour (Colour (0xff050608)); g.fillRoundedRectangle (rr, 4 * s);
    g.setColour (Colour (0xff1d232c)); g.drawRoundedRectangle (rr.reduced (0.5f), 4 * s, 1.0f);
    g.setColour (Colour (0xffe9eef4));
    g.setFont (ed.font (3, 11.0f * s));
    g.drawText (readout > -99.0f ? String (readout, 1) : String ("-inf"), rr.withHeight (17 * s).translated (0, 2 * s), Justification::centred);
    g.setColour (Colour (0xff8d96a4));
    spaced (g, ed.font (1, 7.0f * s, 0.14f), isOut ? "LUFS-S" : "PEAK", rr.withTrimmedTop (17 * s).withHeight (10 * s), Justification::centred);
}

void MeterCol::mouseDown (const MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { ed.mouseDown (e.getEventRelativeTo (&ed)); return; }
    (isOut ? ed.proc.outClip : ed.proc.inClip) = false;
    peakHold = -100.0f;
    for (auto& h : hold) h = -100.0f;
}

//==============================================================================
//  Fenêtre
//==============================================================================
NineEditor::NineEditor (NineProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    fonts.reg  = Typeface::createSystemTypefaceFor (BinaryData::InterMedium_otf,   BinaryData::InterMedium_otfSize);
    fonts.med  = Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_otf, BinaryData::InterSemiBold_otfSize);
    fonts.bold = Typeface::createSystemTypefaceFor (BinaryData::InterBold_otf,     BinaryData::InterBold_otfSize);
    mono       = Typeface::createSystemTypefaceFor (BinaryData::IBMPlexMonoSemiBold_ttf, BinaryData::IBMPlexMonoSemiBold_ttfSize);
    menuLnf.f = fonts;
    logo = Drawable::createFromImageData (BinaryData::NineHandsLogoWhite_svg, BinaryData::NineHandsLogoWhite_svgSize);
    face    = nhrack::makeAnodisedFace (256);
    vuDark  = ImageCache::getFromMemory (BinaryData::vu_dark_png,     BinaryData::vu_dark_pngSize);
    vuLit   = ImageCache::getFromMemory (BinaryData::vu_lit_png,      BinaryData::vu_lit_pngSize);
    mechOff = ImageCache::getFromMemory (BinaryData::vu_mech_off_png, BinaryData::vu_mech_off_pngSize);
    mechOn  = ImageCache::getFromMemory (BinaryData::vu_mech_on_png,  BinaryData::vu_mech_on_pngSize);

    setOpaque (true);
    for (int m = 0; m < NineProcessor::kMods; ++m)
    {
        screens[m] = std::make_unique<Screen> (*this, m);
        if (m == NineProcessor::mComp) screens[m]->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*screens[m]);
        for (int k = 0; k < 5; ++k)
        {
            auto kn = std::make_unique<Knob> (*this, m, kdefs[m][k].id, String::fromUTF8 (kdefs[m][k].label), kdefs[m][k].bip, k == 0);
            const String id = kdefs[m][k].id;
            if (id == "input" || id == "low" || id == "high" || id == "output" || (m == NineProcessor::mEq && id == "gain") || (m == NineProcessor::mLim && id == "gain"))
                kn->format = [] (float v) { return dbStr (v); };
            else if (id == "hpf" || id == "freq") kn->format = [] (float v) { return hzStr (v); };
            else if (id == "peak" || (m == NineProcessor::mComp && id == "gain")) kn->format = [] (float v) { return String ((int) std::round (v)); };
            else if (id == "mix" || id == "linkTrans") kn->format = [] (float v) { return String ((int) std::round (v)) + " %"; };
            else if (id == "q") kn->format = [] (float v) { return String (v, 2); };
            else if (id == "ceiling") kn->format = [] (float v) { return String (v, 1) + " dB"; };
            else if (id == "release") kn->format = [this] (float v) { return (proc.value (NineProcessor::mLim, "autoRel") > 0.5f ? String ("A ") : String()) + String (v, v < 10 ? 1 : 0) + " ms"; };
            else if (id == "lookahead") kn->format = [] (float v) { return String (v, 1) + " ms"; };
            else if (id == "range")
            {
                kn->format = [this] (float v)
                {
                    const bool dyn = proc.value (NineProcessor::mEq, NineProcessor::eqId (proc.eqBand.load(), "dyn")) > 0.5f;
                    return dyn ? dbStr (v) : String ("OFF");
                };
                kn->onChange = [this] (float v)
                {
                    const String did = NineProcessor::eqId (proc.eqBand.load(), "dyn");
                    if (auto* d = proc.param (NineProcessor::mEq, did)) d->setValueNotifyingHost (std::abs (v) >= 0.5f ? 1.0f : 0.0f);
                };
            }
            addAndMakeVisible (*kn);
            knobs.push_back (std::move (kn));
        }
    }
    trimIn  = std::make_unique<Knob> (*this, -1, "trimIn", "TRIM", true, false);
    trimOut = std::make_unique<Knob> (*this, -1, "trimOut", "TRIM", true, false);
    addAndMakeVisible (*trimIn); addAndMakeVisible (*trimOut);
    addAndMakeVisible (meterIn); addAndMakeVisible (meterOut);

    setResizable (true, true);
    setResizeLimits (ui::kW, ui::kH, ui::kMaxW, ui::kMaxH);
    getConstrainer()->setFixedAspectRatio ((double) ui::kW / ui::kH);
    setScaleIndex (nhsize::openIndex ("509", proc.uiSizeIdx.load(), 3));   // taille de l'instance, sinon taille par défaut choisie

    for (auto* prm : proc.getParameters()) lastVals.push_back (prm->getValue());
    shownOrder = proc.getOrder();
    startTimerHz (30);
}

NineEditor::~NineEditor() { PopupMenu::dismissAllActiveMenus(); stopTimer(); hostLock.detach(); }

Font NineEditor::font (int w, float h, float kern) const
{
    Font f = w == 3 ? fnt (mono, h) : fnt (w == 0 ? fonts.reg : w == 1 ? fonts.med : fonts.bold, h);
    return kern != 0.0f ? f.withExtraKerningFactor (kern) : f;
}

int NineEditor::scaleWidth (int idx)
{
    static const int ws[3] = { ui::kW, 1555, ui::kMaxW };
    return ws[jlimit (0, 2, idx)];
}

void NineEditor::setScaleIndex (int idx)
{
    static const int ws[3] = { ui::kW, 1555, ui::kMaxW };
    const int i = jlimit (0, 2, idx);
    setSize (ws[i], (int) std::round ((double) ws[i] * ui::kH / ui::kW));
}

int NineEditor::slotOf (int m) const
{
    for (int i = 0; i < NineProcessor::kMods; ++i) if (shownOrder[(size_t) i] == m) return i;
    return m;
}

Rectangle<float> NineEditor::modRect (int slot) const { return { ui::kModX + ui::kModStep * (float) slot, ui::kModY, ui::kModW, ui::kModH }; }

void NineEditor::resized()
{
    layoutModules();
    const float s = sc();
    auto R = [s] (float x, float y, float w, float h) { return Rectangle<float> (x * s, y * s, w * s, h * s).toNearestInt(); };
    meterIn.setBounds  (R (32.5f, 130.0f, 55.0f, 547.0f));
    meterOut.setBounds (R (1156.5f, 130.0f, 55.0f, 547.0f));
    trimIn->setBounds  (R (60.0f - 48.0f, 758.5f - 44.5f, 96.0f, 132.0f));
    trimOut->setBounds (R (1184.0f - 48.0f, 758.5f - 44.5f, 96.0f, 132.0f));
}

void NineEditor::layoutModules()
{
    const float s = sc();
    auto R = [s] (float x, float y, float w, float h) { return Rectangle<float> (x * s, y * s, w * s, h * s).toNearestInt(); };
    for (int m = 0; m < NineProcessor::kMods; ++m)
    {
        const auto mr = modRect (slotOf (m));
        if (m == NineProcessor::mComp)          // le VU déborde (ombre portée, occlusion)
            screens[m]->setBounds (R (mr.getX() + 18.0f - 20.0f, mr.getY() + 74.0f - 20.0f, 254.0f, 190.0f));
        else
            screens[m]->setBounds (R (mr.getX() + 18.0f, mr.getY() + 74.0f, 214.0f, 150.0f));
        for (int k = 0; k < 5; ++k)
        {
            auto& kn = knobs[(size_t) (m * 5 + k)];
            if (k == 0) kn->setBounds (R (mr.getX() + kHero.x - 70.0f, mr.getY() + kHero.y - 70.0f, 140.0f, 170.0f));
            else        kn->setBounds (R (mr.getX() + kSmall[k - 1].x - 48.0f, mr.getY() + kSmall[k - 1].y - 44.5f, 96.0f, 132.0f));
        }
    }
}

//------------------------------------------------------------------ segments de chaque module
NineEditor::SegDef NineEditor::segDef (int m, int row) const
{
    switch (m)
    {
        case NineProcessor::mPre:  return row == 0 ? SegDef { { "TUBE", "TRANS", "OP-AMP" }, false } : SegDef { { "VINTAGE", "CRISP", "DIGI" }, false };
        case NineProcessor::mComp: return row == 0 ? SegDef { { "COMP", "LIMIT" }, false } : SegDef { { "1 BANDE", "MULTIBANDE" }, true };
        case NineProcessor::mEq:   return row == 0 ? SegDef { { "LOW", "L-MID", "H-MID", "HIGH" }, false } : SegDef { { "CLEAN", "CRISP", "VINTAGE" }, false };
        default:                   return row == 0 ? SegDef { { "CLEAN", "PUNCH", "LOUD", "MODERN" }, false } : SegDef { { "TRUE PEAK", "AUTO REL." }, true };
    }
}

int NineEditor::segActive (int m, int row, int i) const
{
    switch (m)
    {
        case NineProcessor::mPre:  return (int) proc.value (m, "model") == row * 3 + i;
        case NineProcessor::mComp: return row == 0 ? ((proc.value (m, "limit") > 0.5f) == (i == 1)) : ((proc.value (m, "multi") > 0.5f) == (i == 1));
        case NineProcessor::mEq:   return row == 0 ? proc.eqBand.load() == i : proc.eq.analogFlavour.load() == i;
        default:                   return row == 0 ? (int) proc.value (m, "style") == limStyles[i] : proc.value (m, i == 0 ? "truePeak" : "autoRel") > 0.5f;
    }
}

void NineEditor::segClick (int m, int row, int i)
{
    if (! (m == NineProcessor::mEq && row == 0)) beginEdit();
    switch (m)
    {
        case NineProcessor::mPre:  proc.setValue (m, "model", (float) (row * 3 + i)); break;
        case NineProcessor::mComp: proc.setValue (m, row == 0 ? "limit" : "multi", i == 1 ? 1.0f : 0.0f); break;
        case NineProcessor::mEq:
            if (row == 0) proc.eqBand = i;
            else { proc.eq.phaseMode = qmix::analog; proc.eq.analogFlavour = i; static const char* n[3] = { "CLEAN", "CRISP", "VINTAGE" }; showStatus (String ("QMIX  ") + n[i]); }
            break;
        default:
            if (row == 0) proc.setValue (m, "style", (float) limStyles[i]);
            else { const char* id = i == 0 ? "truePeak" : "autoRel"; proc.setValue (m, id, proc.value (m, id) > 0.5f ? 0.0f : 1.0f); }
            break;
    }
    repaint();
}

void NineEditor::segMenu (int m, int row, int i)
{
    String id;
    switch (m)
    {
        case NineProcessor::mPre:  id = "model"; break;
        case NineProcessor::mComp: id = row == 0 ? "limit" : "multi"; break;
        case NineProcessor::mEq:   return;
        default:                   id = row == 0 ? "style" : (i == 0 ? "truePeak" : "autoRel"); break;
    }
    if (auto* p = proc.param (m, id)) showParamMenu (m, id, p->getName (40));
}

Rectangle<float> NineEditor::segRect (int slot, int row, int i, int n) const
{
    const auto mr = modRect (slot);
    const auto c = Rectangle<float> (mr.getX() + 18.0f, mr.getY() + 238.0f + 42.0f * (float) row, 214.0f, 36.0f);
    const float w = (214.0f - 6.0f - 2.0f * (float) (n - 1)) / (float) n;
    return { c.getX() + 3.0f + (float) i * (w + 2.0f), c.getY() + 3.0f, w, 30.0f };
}

std::vector<NineEditor::Hit> NineEditor::hits() const
{
    std::vector<Hit> h;
    for (int m = 0; m < NineProcessor::kMods; ++m)
    {
        const int slot = slotOf (m);
        const auto mr = modRect (slot);
        h.push_back ({ hPower, m, 0, Rectangle<float> (44.0f, 44.0f).withCentre ({ mr.getX() + 220.0f, mr.getY() + 38.0f }) });
        h.push_back ({ hGrip, m, 0, { mr.getX() + 10.0f, mr.getY() + 14.0f, 180.0f, 44.0f } });
        for (int row = 0; row < 2; ++row)
        {
            const int n = segDef (m, row).items.size();
            for (int i = 0; i < n; ++i) h.push_back ({ hSeg, m, row * 10 + i, segRect (slot, row, i, n) });
        }
    }
    h.push_back ({ hUndo, -1, 0, { 931.4f, 20.0f, 44.0f, 44.0f } });
    h.push_back ({ hRedo, -1, 0, { 981.4f, 20.0f, 44.0f, 44.0f } });
    h.push_back ({ hA, -1, 0, { 1034.4f, 28.0f, 34.0f, 28.0f } });
    h.push_back ({ hB, -1, 0, { 1068.4f, 28.0f, 34.0f, 28.0f } });
    h.push_back ({ hOs, -1, 0, { 1111.4f, 25.0f, 60.6f, 34.0f } });
    h.push_back ({ hGear, -1, 0, { 1178.0f, 20.0f, 44.0f, 44.0f } });
    h.push_back ({ hPrev, -1, 0, { 432.0f, 24.0f, 44.0f, 36.0f } });
    h.push_back ({ hNext, -1, 0, { 768.0f, 24.0f, 44.0f, 36.0f } });
    h.push_back ({ hPreset, -1, 0, { 476.0f, 24.0f, 292.0f, 36.0f } });
    return h;
}

//------------------------------------------------------------------ dessin
void NineEditor::renderBackground()
{
    const float s = sc();
    bgCache = Image (Image::RGB, jmax (1, getWidth()), jmax (1, getHeight()), false);
    Graphics g (bgCache);
    const auto all = getLocalBounds().toFloat();
    g.setGradientFill (cssGrad (all, { { 0.0f, Colour (0xff222328) }, { 0.40f, Colour (0xff0c0c0e) }, { 1.0f, Colour (0xff000000) } }));
    g.fillRect (all);
    for (int slot = 0; slot < NineProcessor::kMods; ++slot)
    {
        const auto mr = modRect (slot);
        const auto r = Rectangle<float> (mr.getX() * s, mr.getY() * s, mr.getWidth() * s, mr.getHeight() * s);
        auto L = [&] (float x, float y) { return Point<float> ((mr.getX() + x) * s, (mr.getY() + y) * s); };
        // ombre portée vers le bas à droite, face, reflet satiné, lumière à 45°
        Path body; body.addRoundedRectangle (r, 6 * s);
        shadow (g, body, Colours::black, (int) (34 * s), { (int) (14 * s), (int) (18 * s) });
        shadow (g, body, Colours::black, (int) (16 * s), { (int) (7 * s), (int) (9 * s) });
        shadow (g, body, Colours::black, (int) (5 * s), { (int) (3 * s), (int) (4 * s) });
        // dégradé continu (sans bande satinée ni rupture de pente) : clair en haut à gauche, sombre en bas à droite
        {
            std::vector<std::pair<float, Colour>> st;
            for (int i = 0; i <= 16; ++i)
            {
                    const float t = (float) i / 16.0f, e = t * t * (3.0f - 2.0f * t);
                    st.push_back ({ t, Colour (0xff35373e).interpolatedWith (Colour (0xff050506), 0.15f + 0.85f * (0.55f * t + 0.45f * e)) });
            }
            g.setGradientFill (cssGrad (r, st));
            g.fillPath (body);
        }
        g.setColour (Colours::white.withAlpha (0.24f));
        g.drawLine (r.getX() + 6 * s, r.getY() + 0.5f, r.getRight() - 6 * s, r.getY() + 0.5f, 1.2f);
        g.drawLine (r.getX() + 0.5f, r.getY() + 6 * s, r.getX() + 0.5f, r.getBottom() - 6 * s, 1.2f);
        g.setColour (Colours::black.withAlpha (0.9f));
        g.drawLine (r.getRight() - 0.5f, r.getY() + 6 * s, r.getRight() - 0.5f, r.getBottom() - 6 * s, 1.0f);
        g.drawLine (r.getX() + 6 * s, r.getBottom() - 0.5f, r.getRight() - 6 * s, r.getBottom() - 0.5f, 1.0f);

        {
            const auto c = L (220, 38);
            Path b; b.addEllipse (Rectangle<float> (30 * s, 30 * s).withCentre (c));
            g.setColour (Colours::black.withAlpha (0.85f)); g.fillEllipse (Rectangle<float> (37 * s, 37 * s).withCentre (c));
            shadow (g, b, Colours::black, (int) (12 * s), { (int) (6 * s), (int) (8 * s) });
            shadow (g, b, Colours::black, (int) (4 * s), { (int) (2 * s), (int) (3 * s) });
            g.setGradientFill (ColourGradient (Colour (0xff5a5e66), c.x - 6 * s, c.y - 7 * s, Colour (0xff111214), c.x + 12 * s, c.y + 12 * s, true));
            g.fillPath (b);
            g.setColour (Colours::white.withAlpha (0.30f)); g.drawEllipse (Rectangle<float> (29 * s, 29 * s).withCentre (c.translated (0.4f, 0.4f)), 0.8f);
        }
    }
}

void NineEditor::paint (Graphics& g)
{
    const float s = sc();
    // châssis, ombres portées et faces (lumière à 45° en haut à gauche) : image mise en cache
    if (! bgCache.isValid() || bgCache.getWidth() != getWidth() || bgCache.getHeight() != getHeight()) renderBackground();
    g.drawImageAt (bgCache, 0, 0);
    const auto clip = g.getClipBounds().toFloat();

    if (clip.getY() < ui::kModY * s) paintTopBar (g, s);

    // libellés IN / OUT
    g.setColour (Colour (0xff9aa0a8));
    spaced (g, font (2, 10.0f * s, 0.2f), "IN",  { 30 * s, 108 * s, 60 * s, 12 * s }, Justification::centred);
    spaced (g, font (2, 10.0f * s, 0.2f), "OUT", { 1154 * s, 108 * s, 60 * s, 12 * s }, Justification::centred);

    for (int slot = 0; slot < NineProcessor::kMods; ++slot) paintModule (g, slot, s);

    // glisser-déposer d'un module : repère d'insertion
    if (dragSlot >= 0 && dropSlot >= 0 && dropSlot != dragSlot)
    {
        const float x = (dropSlot > dragSlot ? modRect (dropSlot).getRight() + 4.0f : modRect (dropSlot).getX() - 4.0f) * s;
        const Colour c = ui::accent[shownOrder[(size_t) dragSlot]];
        g.setColour (c.withAlpha (0.35f)); g.fillRoundedRectangle (Rectangle<float> (x - 4 * s, ui::kModY * s, 8 * s, ui::kModH * s), 4 * s);
        g.setColour (c); g.fillRoundedRectangle (Rectangle<float> (x - 1.5f * s, ui::kModY * s, 3 * s, ui::kModH * s), 1.5f * s);
    }
}

void NineEditor::paintTopBar (Graphics& g, float s)
{
    // logo NINE HANDS | DSP, trait, 509, CHANNEL STRIP
    if (logo != nullptr) logo->drawWithin (g, Rectangle<float> (22 * s, 33 * s, 191 * s, 18 * s), RectanglePlacement::centred, 1.0f);
    g.setColour (Colour (0xff2a2f37)); g.fillRect (Rectangle<float> (227 * s, 30 * s, 1 * s, 24 * s));
    g.setColour (Colour (0xfff2f4f7));
    spaced (g, font (2, 22.2f * s, -0.01f), "509", { 240 * s, 30 * s, 60 * s, 24 * s }, Justification::centredLeft);
    g.setColour (Colour (0xff80858d));
    spaced (g, font (1, 8.5f * s, 0.24f), "CHANNEL STRIP", { 292 * s, 37 * s, 120 * s, 10 * s }, Justification::centredLeft);

    // barre de presets (référence : Strong Pickle) ; la ligne d'état la remplace pendant les réglages
    {
        const auto r = Rectangle<float> (432 * s, 24 * s, 380 * s, 36 * s);
        g.setColour (Colour (0xff08090a)); g.fillRoundedRectangle (r, 7 * s);
        g.setColour (Colours::black.withAlpha (0.9f)); g.drawRoundedRectangle (r.reduced (0.5f), 7 * s, 1.0f);
        {
            g.saveState(); Path cp; cp.addRoundedRectangle (r, 7 * s); g.reduceClipRegion (cp);
            g.setGradientFill (ColourGradient (Colours::black, 0, r.getY(), Colours::transparentBlack, 0, r.getY() + 8 * s, false)); g.fillRect (r.withHeight (8 * s));
            g.restoreState();
        }
        g.setColour (Colours::white.withAlpha (0.11f)); g.drawHorizontalLine ((int) r.getBottom(), r.getX() + 6 * s, r.getRight() - 6 * s);
        auto arrow = [&] (float cx, bool left)
        {
            Path p; const float cy = r.getCentreY(), w = 4.5f * s, h = 5.5f * s;
            if (left) p.addTriangle (cx + w * 0.5f, cy - h, cx + w * 0.5f, cy + h, cx - w, cy);
            else      p.addTriangle (cx - w * 0.5f, cy - h, cx - w * 0.5f, cy + h, cx + w, cy);
            g.setColour (Colour (0xffa7acb3)); g.fillPath (p);
        };
        arrow (454 * s, true); arrow (790 * s, false);
        const auto tr = r.reduced (46 * s, 0);
        if (statusAlpha > 0.001f)
        {
            g.setColour (Colour (0xffeef0f2).withAlpha (statusAlpha));
            spaced (g, font (1, 12.0f * s, 0.08f), status, tr, Justification::centred);
        }
        if (statusAlpha < 0.999f)
        {
            g.setColour (Colour (0xffeef0f2).withAlpha (1.0f - statusAlpha));
            spaced (g, font (1, 13.0f * s, 0.02f), proc.presetName + (proc.presetDirty.load() ? " *" : ""), tr, Justification::centred);
        }
    }

    // annuler / rétablir
    auto icon = [&] (Rectangle<float> r, const char* svgPath, bool enabled)
    {
        Path p = Drawable::parseSVGPath (svgPath);
        const auto b = Rectangle<float> (16 * s, 16 * s).withCentre (r.getCentre());
        p.applyTransform (AffineTransform::scale (s).translated (b.getX(), b.getY()));
        g.setColour (Colour (0xffa7acb3).withAlpha (enabled ? 1.0f : 0.35f));
        g.strokePath (p, PathStrokeType (1.5f * s, PathStrokeType::curved, PathStrokeType::rounded));
    };
    icon ({ 931.4f * s, 20 * s, 44 * s, 44 * s }, "M5 4L2 7l3 3M2 7h8a4 4 0 0 1 0 8H8", proc.canUndo());
    icon ({ 981.4f * s, 20 * s, 44 * s, 44 * s }, "M11 4l3 3-3 3M14 7H6a4 4 0 0 0 0 8h2", proc.canRedo());
    icon ({ 1178 * s, 20 * s, 44 * s, 44 * s }, "M8 5.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5zM8 1v2M8 13v2M1 8h2M13 8h2M3 3l1.4 1.4M11.6 11.6L13 13M3 13l1.4-1.4M11.6 4.4L13 3", true);

    // A / B
    {
        const auto r = Rectangle<float> (1031.4f * s, 25 * s, 74 * s, 34 * s);
        g.setColour (Colour (0xff08090a)); g.fillRoundedRectangle (r, 7 * s);
        for (int i = 0; i < 2; ++i)
        {
            const auto b = Rectangle<float> ((1034.4f + 34.0f * (float) i) * s, 28 * s, 34 * s, 28 * s);
            const bool a = proc.abSlot == i;
            if (a) { g.setColour (Colour (0xff2d3036)); g.fillRoundedRectangle (b, 5 * s); }
            g.setColour (a ? Colour (0xffeef0f2) : Colour (0xff80858d));
            spaced (g, font (2, 11.0f * s), i == 0 ? "A" : "B", b, Justification::centred);
        }
    }
    // suréchantillonnage
    {
        const auto r = Rectangle<float> (1111.4f * s, 25 * s, 60.6f * s, 34 * s);
        g.setColour (Colour (0xff08090a)); g.fillRoundedRectangle (r, 7 * s);
        g.setColour (Colour (0xff80858d));
        spaced (g, font (2, 9.0f * s, 0.14f), "OS", r.withTrimmedLeft (12 * s).withWidth (18 * s), Justification::centredLeft);
        g.setColour (Colour (0xffcfd2d7));
        spaced (g, font (3, 11.0f * s), proc.quality.load() == 1 ? String::fromUTF8 ("4\xc3\x97") : String::fromUTF8 ("1\xc3\x97"),
                r.withTrimmedLeft (32 * s).withWidth (24 * s), Justification::centredLeft);
    }
}

void NineEditor::paintModule (Graphics& g, int slot, float s)
{
    const int m = shownOrder[(size_t) slot];
    const bool on = proc.value (m, "power") > 0.5f;
    const Colour acc = on ? ui::accent[m] : ui::off;
    const auto mr = modRect (slot);
    const auto r = Rectangle<float> (mr.getX() * s, mr.getY() * s, mr.getWidth() * s, mr.getHeight() * s);
    auto L = [&] (float x, float y) { return Point<float> ((mr.getX() + x) * s, (mr.getY() + y) * s); };
    auto LR = [&] (float x, float y, float w, float h) { return Rectangle<float> ((mr.getX() + x) * s, (mr.getY() + y) * s, w * s, h * s); };

    // ombres, face et arêtes : dans bgCache (renderBackground)
    Path body; body.addRoundedRectangle (r, 6 * s);
    const auto clip = g.getClipBounds().toFloat();
    if (! clip.intersects (r)) return;

    // liseré de couleur en haut
    {
        const auto lr = LR (18, 0, 214, 3);
        if (on) { g.setColour (acc.withAlpha (0.45f * glow())); g.fillRoundedRectangle (lr.expanded (0, 4 * s).withTrimmedTop (4 * s), 4 * s); }
        Path p; p.addRoundedRectangle (lr.getX(), lr.getY(), lr.getWidth(), lr.getHeight(), 3 * s, 3 * s, false, false, true, true);
        g.setColour (acc); g.fillPath (p);
    }

    // poignée (six points), nom, sous-titre
    g.setColour (ui::faint);
    for (float x : { 2.0f, 7.0f }) for (float y : { 2.0f, 7.0f, 12.0f })
        g.fillEllipse (Rectangle<float> (2.6f * s, 2.6f * s).withCentre (L (18 + x, 31 + y)));
    g.setColour (ui::text);
    spaced (g, font (2, 19.0f * s, -0.01f), NineProcessor::modName (m), LR (37, 20.5f, 170, 23), Justification::centredLeft);
    g.setColour (ui::dim);
    spaced (g, font (1, 8.5f * s, 0.2f), modSub[m], LR (37, 44.5f, 180, 11), Justification::centredLeft);

    // bouton marche / bypass (pictogramme lumineux)
    {
        const auto c = L (220, 38);
        const float pg = powerGlow[m];
        const Colour ic = Colour (0xff3a3e45).interpolatedWith (ui::accent[m], pg);
        Path sym;
        sym.addCentredArc (c.x, c.y + 0.5f * s, 5.2f * s, 5.2f * s, 0.0f, 0.62f, MathConstants<float>::twoPi - 0.62f, true);
        sym.startNewSubPath (c.x, c.y - 6.0f * s); sym.lineTo (c.x, c.y - 0.5f * s);
        if (pg > 0.01f) { g.setColour (ui::accent[m].withAlpha (0.35f * pg * glow())); g.strokePath (sym, PathStrokeType (4.5f * s, PathStrokeType::curved, PathStrokeType::rounded)); }
        g.setColour (ic); g.strokePath (sym, PathStrokeType (1.8f * s, PathStrokeType::curved, PathStrokeType::rounded));
    }

    // sélecteurs (deux rangées)
    for (int row = 0; row < 2; ++row)
    {
        const auto def = segDef (m, row);
        const int n = def.items.size();
        const auto cr = LR (18, 238 + 42.0f * (float) row, 214, 36);
        g.setColour (Colour (0xff0a0a0b)); g.fillRoundedRectangle (cr, 8 * s);
        {
            g.saveState();
            Path cp; cp.addRoundedRectangle (cr, 8 * s); g.reduceClipRegion (cp);
            g.setGradientFill (ColourGradient (Colours::black, 0, cr.getY(), Colours::transparentBlack, 0, cr.getY() + 9 * s, false)); g.fillRect (cr.withHeight (9 * s));
            g.setGradientFill (ColourGradient (Colours::black, cr.getX(), 0, Colours::transparentBlack, cr.getX() + 8 * s, 0, false)); g.fillRect (cr.withWidth (8 * s));
            g.restoreState();
        }
        g.setColour (Colours::black.withAlpha (0.9f));
        g.drawLine (cr.getX() + 6 * s, cr.getY() - 0.5f, cr.getRight() - 6 * s, cr.getY() - 0.5f, 1.2f);
        g.setColour (Colours::white.withAlpha (0.13f));
        g.drawLine (cr.getX() + 6 * s, cr.getBottom() + 0.5f, cr.getRight() - 6 * s, cr.getBottom() + 0.5f, 1.0f);
        g.drawLine (cr.getRight() + 0.5f, cr.getY() + 6 * s, cr.getRight() + 0.5f, cr.getBottom() - 6 * s, 1.0f);
        for (int i = 0; i < n; ++i)
        {
            const auto ir = segRect (slot, row, i, n);
            const auto rr = Rectangle<float> (ir.getX() * s, ir.getY() * s, ir.getWidth() * s, ir.getHeight() * s);
            const bool a = segActive (m, row, i) != 0;
            Colour c = acc;
            if (m == NineProcessor::mEq && row == 0) c = on ? ui::band[i] : ui::off;
            const auto tf = font (2, 9.5f * s, 0.08f);
            if (def.toggles)
            {
                const auto led = Rectangle<float> (6 * s, 6 * s);
                const float tw = GlyphArrangement::getStringWidth (tf, def.items[i]);
                const float x0 = rr.getCentreX() - (tw + 13 * s) * 0.5f;
                const auto lr = led.withCentre ({ x0 + 3 * s, rr.getCentreY() });
                if (a && on) { g.setColour (c.withAlpha (0.45f * glow())); g.fillEllipse (lr.expanded (3 * s)); }
                g.setColour (a ? c : Colour (0xff3a3c40)); g.fillEllipse (lr);
                g.setColour (a ? ui::text.withMultipliedAlpha (on ? 1.0f : 0.6f) : ui::dim);
                spaced (g, tf, def.items[i], Rectangle<float> (x0 + 13 * s, rr.getY(), tw + 4 * s, rr.getHeight()), Justification::centredLeft);
            }
            else
            {
                if (a)
                {
                    if (on) { g.setColour (c.withAlpha (0.33f * glow())); g.fillRoundedRectangle (rr.expanded (3 * s), 7 * s); }
                    g.setColour (c); g.fillRoundedRectangle (rr, 5 * s);
                    g.setColour (Colours::white.withAlpha (0.35f)); g.drawLine (rr.getX() + 4 * s, rr.getY() + 0.5f, rr.getRight() - 4 * s, rr.getY() + 0.5f, 1.0f);
                    g.setColour (Colour (0xff0d0e10));
                }
                else g.setColour (ui::dim);
                spaced (g, tf, def.items[i], rr, Justification::centred);
            }
        }
    }

    // module éteint : façade assombrie (les potards et l'écran s'assombrissent eux-mêmes)
    if (! on) { g.setColour (Colours::black.withAlpha (0.38f)); g.fillPath (body); }

    // glisser : module saisi
    if (dragSlot == slot) { g.setColour (acc.withAlpha (0.6f)); g.drawRoundedRectangle (r.reduced (1.0f), 6 * s, 2.0f * s); }
}

//------------------------------------------------------------------ souris
void NineEditor::mouseDown (const MouseEvent& e)
{
    const float s = sc();
    const auto pt = e.position / s;
    for (auto& h : hits())
    {
        if (! h.r.contains (pt)) continue;
        if (e.mods.isPopupMenu())
        {
            if (h.kind == hPower) { showParamMenu (h.module, "power", String (NineProcessor::modName (h.module)) + " On / Off"); return; }
            if (h.kind == hSeg)   { segMenu (h.module, h.index / 10, h.index % 10); return; }
            if (h.kind == hGrip)  { showModuleMenu (h.module); return; }
            break;
        }
        switch (h.kind)
        {
            case hPower: beginEdit(); proc.setValue (h.module, "power", proc.moduleOn (h.module) ? 0.0f : 1.0f); repaint(); return;
            case hSeg:   segClick (h.module, h.index / 10, h.index % 10); return;
            case hGrip:  dragSlot = slotOf (h.module); dropSlot = dragSlot; dragX = pt.x; repaint(); return;
            case hUndo:  if (proc.undo()) { showStatus ("UNDO"); repaint(); } return;
            case hRedo:  if (proc.redo()) { showStatus ("REDO"); repaint(); } return;
            case hA:     proc.switchAB (0); showStatus ("A"); repaint(); return;
            case hB:     proc.switchAB (1); showStatus ("B"); repaint(); return;
            case hOs:
            {
                PopupMenu m; m.setLookAndFeel (&menuLnf);
                NineMenu::addHeader (m, fonts, NineMenu::icoSlope, ui::accent[0], "Oversampling", "PreMix, CompMix, LMix");
                m.addItem (1, String::fromUTF8 ("1\xc3\x97  (No Latency)"), true, proc.quality.load() == 0);
                m.addItem (2, String::fromUTF8 ("4\xc3\x97  (Best Quality)"), true, proc.quality.load() == 1);
                m.showMenuAsync (menuAt(), [this, alive = Component::SafePointer<Component> (this)] (int r) { if (alive == nullptr) return; if (r > 0) { beginEdit(); proc.applyQuality (r - 1); repaint(); } });
                return;
            }
            case hGear:   showMainMenu(); return;
            case hPrev:   { const int n = proc.getNumPrograms(), cp = proc.currentPreset.load(); proc.pushUndo(); proc.setCurrentProgram (cp <= 0 ? n - 1 : cp - 1); repaint(); return; }
            case hNext:   { const int n = proc.getNumPrograms(), cp = proc.currentPreset.load(); proc.pushUndo(); proc.setCurrentProgram ((cp + 1) % n); repaint(); return; }
            case hPreset: showPresetMenu(); return;
            default: break;
        }
    }
    if (e.mods.isPopupMenu()) showMainMenu();
}

void NineEditor::mouseDrag (const MouseEvent& e)
{
    if (dragSlot < 0) return;
    const float x = e.position.x / sc();
    const int ns = jlimit (0, NineProcessor::kMods - 1, (int) std::floor ((x - ui::kModX + 4.0f) / ui::kModStep));
    if (ns != dropSlot) { dropSlot = ns; repaint(); }
}

void NineEditor::mouseUp (const MouseEvent&)
{
    if (dragSlot < 0) return;
    if (dropSlot >= 0 && dropSlot != dragSlot)
    {
        beginEdit();
        auto o = proc.getOrder();
        const int mv = o[(size_t) dragSlot];
        std::vector<int> v (o.begin(), o.end());
        v.erase (v.begin() + dragSlot);
        v.insert (v.begin() + dropSlot, mv);
        proc.setOrder ({ v[0], v[1], v[2], v[3] });
        String t; for (int i = 0; i < 4; ++i) t << NineProcessor::modName (v[(size_t) i]) << (i < 3 ? "  >  " : "");
        showStatus (t.toUpperCase());
    }
    dragSlot = dropSlot = -1;
    repaint();
}

void NineEditor::mouseMove (const MouseEvent& e)
{
    const auto pt = e.position / sc();
    for (auto& h : hits())
        if (h.r.contains (pt)) { setMouseCursor (h.kind == hGrip ? MouseCursor::DraggingHandCursor : MouseCursor::PointingHandCursor); return; }
    setMouseCursor (MouseCursor::NormalCursor);
}

//------------------------------------------------------------------ menus (design d'Octopus, ouverts là où on clique)
void NineEditor::showParamMenu (int module, const String& id, const String& title)
{
    const int cc = proc.ccFor (module, id);
    PopupMenu m; m.setLookAndFeel (&menuLnf);
    NineMenu::addHeader (m, fonts, NineMenu::icoMidi, ui::accent[module], String (NineProcessor::modName (module)) + "  " + title,
                         cc >= 0 ? "MIDI CC " + String (cc) : String ("No MIDI CC"));
    m.addItem (1, "MIDI Learn");
    m.addItem (2, "Clear MIDI", cc >= 0);
    if (proc.learning()) m.addItem (3, "Cancel MIDI Learn");
    m.showMenuAsync (menuAt(), [this, module, id, alive = Component::SafePointer<Component> (this)] (int r)
    {
        if (alive == nullptr) return;
        if (r == 1) { proc.learn (module, id); showStatus ("MIDI LEARN  " + id.toUpperCase()); }
        else if (r == 2) proc.clearMidi (module, id);
        else if (r == 3) proc.cancelLearn();
    });
}

void NineEditor::showModuleMenu (int mod)
{
    PopupMenu m; m.setLookAndFeel (&menuLnf);
    NineMenu::addHeader (m, fonts, NineMenu::icoBypass, ui::accent[mod], NineProcessor::modName (mod), modSub[mod]);
    m.addItem (1, "Power", true, proc.moduleOn (mod));
    if (mod == NineProcessor::mPre)
    {
        m.addItem (10, "Bus Mode", true, proc.value (mod, "bus") > 0.5f);
        m.addItem (11, "Transformer", true, proc.value (mod, "xfmr") > 0.5f);
        m.addItem (12, "Auto Gain", true, proc.value (mod, "autogain") > 0.5f);
    }
    else if (mod == NineProcessor::mLim)
    {
        PopupMenu st;
        for (int i = 0; i < lmix::numStyles; ++i) st.addItem (20 + i, lmix::styleName (i), true, (int) proc.value (mod, "style") == i);
        m.addSubMenu ("Style", st);
        m.addItem (30, "Unity Gain", true, proc.value (mod, "unity") > 0.5f);
        m.addItem (31, "DC Offset Filter", true, proc.value (mod, "dc") > 0.5f);
    }
    m.addSeparator();
    m.addItem (2, "Move Left", slotOf (mod) > 0);
    m.addItem (3, "Move Right", slotOf (mod) < NineProcessor::kMods - 1);
    m.showMenuAsync (menuAt(), [this, mod, alive = Component::SafePointer<Component> (this)] (int r)
    {
        if (alive == nullptr) return;
        if (r <= 0) return;
        beginEdit();
        auto tog = [&] (const char* id) { proc.setValue (mod, id, proc.value (mod, id) > 0.5f ? 0.0f : 1.0f); };
        if (r == 1) tog ("power");
        else if (r == 10) tog ("bus");
        else if (r == 11) tog ("xfmr");
        else if (r == 12) tog ("autogain");
        else if (r >= 20 && r < 30) proc.setValue (mod, "style", (float) (r - 20));
        else if (r == 30) tog ("unity");
        else if (r == 31) tog ("dc");
        else if (r == 2 || r == 3)
        {
            auto o = proc.getOrder();
            const int sl = slotOf (mod), to = sl + (r == 2 ? -1 : 1);
            std::swap (o[(size_t) sl], o[(size_t) to]);
            proc.setOrder (o);
        }
        repaint();
    });
}

// presets d'usine rangés par catégorie (« Catégorie · Nom » → sous-menu)
static void addFactoryPresets (PopupMenu& m, NineProcessor& proc)
{
    const int n = proc.getNumPrograms();
    const String sep = String::fromUTF8 (" \xc2\xb7 ");
    StringArray cats; std::vector<PopupMenu> subs;
    for (int i = 0; i < n; ++i)
    {
        const String nm = proc.getProgramName (i);
        const bool ticked = proc.currentPreset.load() == i && ! proc.presetDirty.load();
        if (! nm.contains (sep)) { m.addItem (1 + i, nm, true, ticked); continue; }
        const String cat = nm.upToFirstOccurrenceOf (sep, false, false);
        int c = cats.indexOf (cat);
        if (c < 0) { cats.add (cat); subs.emplace_back(); c = cats.size() - 1; }
        subs[(size_t) c].addItem (1 + i, nm.fromFirstOccurrenceOf (sep, false, false), true, ticked);
    }
    for (int c = 0; c < cats.size(); ++c)
    {
        bool any = false;
        for (int i = 0; i < n; ++i) if (proc.getProgramName (i).startsWith (cats[c] + sep) && proc.currentPreset.load() == i && ! proc.presetDirty.load()) any = true;
        m.addSubMenu (cats[c], subs[(size_t) c], true, nullptr, any);
    }
}

void NineEditor::showPresetMenu()
{
    PopupMenu m; m.setLookAndFeel (&menuLnf);
    NineMenu::addHeader (m, fonts, NineMenu::icoPreset, ui::accent[0], "Presets", proc.presetName);
    addFactoryPresets (m, proc);
    m.addSeparator();
    m.addItem (90, "Save Preset...");
    m.addItem (91, "Load Preset...");
    m.addItem (92, "Copy A To B", true, false);
    const float s = sc();
    m.showMenuAsync (NineHandsWindow::centredOn (m, menuLnf, localAreaToGlobal (Rectangle<float> (432 * s, 24 * s, 380 * s, 36 * s).toNearestInt())), [this, alive = Component::SafePointer<Component> (this)] (int r)
    {
        if (alive == nullptr) return;
        if (r >= 1 && r < 90) { proc.pushUndo(); proc.setCurrentProgram (r - 1); }
        else if (r == 90) savePreset();
        else if (r == 91) loadPreset();
        else if (r == 92) { proc.copyAB(); showStatus ("A > B"); }
        repaint();
    });
}

void NineEditor::showMainMenu()
{
    PopupMenu m; m.setLookAndFeel (&menuLnf);
    NineMenu::addHeader (m, fonts, NineMenu::icoPreset, ui::accent[0], "509", "Channel Strip  PreMix  CompMix  QMix  LMix");
    PopupMenu pres, midi, size, gl;
    addFactoryPresets (pres, proc);
    pres.addSeparator();
    pres.addItem (90, "Save Preset...");
    pres.addItem (91, "Load Preset...");
    midi.addItem (160, "Right-click a knob or button to learn", false, false);
    if (proc.learning()) midi.addItem (161, "Cancel MIDI Learn");
    static const char* sz[3] = { "60 %", "75 %", "100 %" };
    const int defSz = nhsize::defaultIndex ("509", 3);
    const int cur = nhsize::openIndex ("509", proc.uiSizeIdx.load(), 3);
    PopupMenu defSizes;
    for (int i = 0; i < 3; ++i)
    {
        size.addItem (170 + i, String (sz[i]) + (i == defSz ? "  (Default)" : ""), true, cur == i);
        defSizes.addItem (nhsize::idDefault + i, sz[i], true, i == defSz);
    }
    size.addSeparator();
    size.addSubMenu ("Default Size", defSizes);     // taille des nouvelles fenêtres, commune à toutes les instances
    for (int i = 0; i < 4; ++i) gl.addItem (180 + i, String ((i + 1) * 25) + " %", true, proc.glowIdx.load() == i);
    m.addSubMenu ("Presets", pres);
    m.addItem (100, "Copy A To B");
    m.addItem (101, "Reset Chain Order");
    m.addSeparator();
    m.addSubMenu ("MIDI", midi);
    m.addSubMenu ("Plugin Size", size);
    m.addSubMenu ("Glow Intensity", gl);
    m.showMenuAsync (menuAt(), [this, alive = Component::SafePointer<Component> (this)] (int r)
    {
        if (alive == nullptr) return;
        if (r >= 1 && r < 90) { proc.pushUndo(); proc.setCurrentProgram (r - 1); }
        else if (r == 90) savePreset();
        else if (r == 91) loadPreset();
        else if (r == 100) { proc.copyAB(); showStatus ("A > B"); }
        else if (r == 101) { beginEdit(); proc.setOrder ({ 0, 1, 2, 3 }); }
        else if (r == 161) proc.cancelLearn();
        else if (r >= 170 && r < 173) { proc.uiSizeIdx = r - 170; setScaleIndex (r - 170); }
        else if (r >= nhsize::idDefault && r < nhsize::idDefault + 3) { nhsize::setDefaultIndex ("509", r - nhsize::idDefault); proc.uiSizeIdx = -1; setScaleIndex (r - nhsize::idDefault); }
        else if (r >= 180 && r < 184) proc.glowIdx = r - 180;
        repaint();
    });
}

void NineEditor::savePreset()
{
    auto fc = std::make_shared<FileChooser> ("Save 509 preset", proc.userPresetFolder().getChildFile (proc.presetName + ".n509"), "*.n509");
    fc->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting, [this, fc] (const FileChooser& c)
    {
        auto f = c.getResult();
        if (f == File()) return;
        f = NineHandsSettings::withExtension (f, "n509");
        if (auto xml = proc.saveTree (false).createXml()) xml->writeTo (f);
        proc.presetName = f.getFileNameWithoutExtension();
        proc.presetDirty = false;
        showStatus ("PRESET SAVED");
        repaint();
    });
}

void NineEditor::loadPreset()
{
    auto fc = std::make_shared<FileChooser> ("Load 509 preset", proc.userPresetFolder(), "*.n509");
    fc->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this, fc] (const FileChooser& c)
    {
        const auto f = c.getResult();
        if (! f.existsAsFile()) return;
        if (auto xml = XmlDocument::parse (f))
        {
            proc.pushUndo();
            auto t = ValueTree::fromXml (*xml);
            const auto nm = f.getFileNameWithoutExtension();
            proc.runMuted ([this, t, nm]
            {
                proc.loadTree (t, false);
                proc.presetName = nm;
                proc.currentPreset = -1;
                proc.presetDirty = false;
                ++proc.presetSerial;
            });
            repaint();
        }
    });
}

//------------------------------------------------------------------ fenêtre du DAW (taille mini, rendu logiciel)
void NineEditor::useSoftwareRenderer()
{
    auto* peer = getPeer();
    if ((void*) peer != lastPeer) { lastPeer = (void*) peer; repaint(); }
    lastRendererCheck = nowS();
   #if JUCE_WINDOWS
    if (peer != nullptr)
    {
        int sw = peer->getAvailableRenderingEngines().indexOf ("Software Renderer");
        if (sw < 0) sw = 0;
        if (peer->getCurrentRenderingEngine() != sw) peer->setCurrentRenderingEngine (sw);
    }
   #endif
}

void NineEditor::trackHostWindow()
{
    if (auto* peer = getPeer())
    {
        void* handle = peer->getNativeHandle();
        if (handle != nullptr && ! hostLock.isAttachedTo (handle))
        {
            Component::SafePointer<Component> top (&peer->getComponent());
            hostLock.attach (handle, [top] { return top != nullptr ? top->getWidth() : 0; });
            hostLock.setMinimumSize (ui::kW, ui::kH);
            hostLock.setMaximumSize (ui::kMaxW, ui::kMaxH);
            hostLock.enforceNow();
        }
        if (getWidth() < ui::kW - 2) hostLock.enforceNow();
    }
    else hostLock.detach();
}

void NineEditor::parentHierarchyChanged() { useSoftwareRenderer(); trackHostWindow(); }
void NineEditor::visibilityChanged()      { useSoftwareRenderer(); if (isShowing()) repaint(); }

//------------------------------------------------------------------ 30 Hz
void NineEditor::timerCallback()
{
    const double t = nowS();
    if ((void*) getPeer() != lastPeer || t - lastRendererCheck > 1.0) { useSoftwareRenderer(); trackHostWindow(); }
    sizeKeeper.tick (*this, getWidth(), [this] { return scaleWidth (nhsize::openIndex ("509", proc.uiSizeIdx.load(), 3)); }, [this] (int) { setScaleIndex (nhsize::openIndex ("509", proc.uiSizeIdx.load(), 3)); });

    // ordre de la chaîne
    if (proc.getOrder() != shownOrder) { shownOrder = proc.getOrder(); layoutModules(); repaint(); }

    // réglages changés (souris, automation, MIDI) -> ligne d'état
    auto& params = proc.getParameters();
    bool facade = false;
    if (const int serial = proc.loadSerial.load(); serial != lastLoadSerial)            // preset, A / B, annulation : tout change d'un coup
    {
        lastLoadSerial = serial;
        for (int i = 0; i < params.size() && i < (int) lastVals.size(); ++i) lastVals[(size_t) i] = params[i]->getValue();
        facade = true;
    }
    if (const int serial = proc.presetSerial.load(); serial != lastPresetSerial) { lastPresetSerial = serial; statusTime = -10.0; }   // nom du preset tout de suite
    for (int i = 0; i < params.size() && i < (int) lastVals.size(); ++i)
    {
        const float v = params[i]->getValue();
        if (std::abs (v - lastVals[(size_t) i]) > 1.0e-5f)
        {
            lastVals[(size_t) i] = v;
            auto* wp = dynamic_cast<AudioProcessorParameterWithID*> (params[i]);
            if (wp == nullptr) continue;
            String nm = wp->getName (48).toUpperCase();
            String txt = nm + "   " + wp->getCurrentValueAsText() + (wp->getLabel().isNotEmpty() ? " " + wp->getLabel() : String());
            if (wp->paramID.endsWith ("_power")) txt = nm.upToFirstOccurrenceOf (" ", false, false) + (v > 0.5f ? "  ON" : "  BYPASSED");
            showStatus (txt);
            if (! wp->paramID.endsWith ("_os")) proc.presetDirty = true;
            facade = true;
        }
    }
    if (proc.glowIdx.load() != lastGlow) { lastGlow = proc.glowIdx.load(); facade = true; }
    for (int m = 0; m < NineProcessor::kMods; ++m)
    {
        const float tg = proc.moduleOn (m) ? 1.0f : 0.0f;
        // pas d'oscillation une fois la cible atteinte (sinon l'interrupteur scintille et tout est redessiné à 30 Hz)
        const float ng = tg > powerGlow[m] ? jmin (tg, powerGlow[m] + 0.45f) : tg < powerGlow[m] ? jmax (tg, powerGlow[m] - 0.28f) : tg;
        if (std::abs (ng - powerGlow[m]) > 0.001f) { powerGlow[m] = ng; facade = true; }
    }

    // MIDI Learn
    for (auto* e : { (AudioProcessor*) &proc.pre, (AudioProcessor*) &proc.comp, (AudioProcessor*) &proc.eq, (AudioProcessor*) &proc.lim })
    {
        std::atomic<int>* ll = nullptr; std::atomic<int>* map = nullptr;
        if (e == &proc.pre)  { ll = &proc.pre.lastLearnedCc;  map = proc.pre.ccMap; }
        if (e == &proc.comp) { ll = &proc.comp.lastLearnedCc; map = proc.comp.ccMap; }
        if (e == &proc.eq)   { ll = &proc.eq.lastLearnedCc;   map = proc.eq.ccMap; }
        if (e == &proc.lim)  { ll = &proc.lim.lastLearnedCc;  map = proc.lim.ccMap; }
        const int cc = ll->exchange (-1);
        if (cc >= 0)
        {
            const int pi = map[cc].load();
            if (pi >= 0 && pi < e->getParameters().size()) showStatus ("CC " + String (cc) + "  " + e->getParameters()[pi]->getName (40).toUpperCase());
        }
    }
    if (proc.learning()) { if (t - statusTime > 0.4) showStatus ("MIDI LEARN  move a controller"); }

    const float na = t - statusTime < 2.5 && status.isNotEmpty() ? 1.0f : 0.0f;       // ligne d'état sans fondu ; ensuite le nom revient, jamais d'écran vide
    if (std::abs (na - statusAlpha) > 0.001f || (na > 0.0f && status != lastStatusDrawn)) { statusAlpha = na; lastStatusDrawn = status; repaint (Rectangle<float> (430 * sc(), 22 * sc(), 384 * sc(), 40 * sc()).toNearestInt()); }

    if (facade) repaint();
    for (auto& k : knobs) k->tick();
    trimIn->tick(); trimOut->tick();
    for (auto& sc : screens) sc->tick();
    meterIn.tick(); meterOut.tick();
}
