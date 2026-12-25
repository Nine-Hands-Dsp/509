#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "NhRackKnob.h"
#include "NineMenu.h"
#include "WindowMinSize.h"
#include "NineHandsDefaultSize.h"

//==============================================================================
//  Fenêtre de 509 : châssis série 500 « noir verre », potards de PreMix, VU d'Anode,
//  écrans de QMix et LMix. Coordonnées de la maquette (1244 x 862 = « 60 % »).
//==============================================================================
namespace ui
{
    using juce::Colour;
    constexpr int kW = 1244, kH = 862;                 // taille par défaut, annoncée « 60 % »
    constexpr int kMaxW = 2073, kMaxH = 1437;          // 100 %
    constexpr float kModX = 110.0f, kModY = 82.0f, kModW = 250.0f, kModH = 758.0f, kModStep = 258.0f;

    const Colour text (0xffeceef1), dim (0xff8c9097), faint (0xff50535a), off (0xff6a707a);
    const Colour accent[4] = { Colour (0xffffb24a), Colour (0xff5ff0a6), Colour (0xff5aa9ff), Colour (0xffff4b4e) };
    const Colour band[4]   = { Colour (0xffff5a5f), Colour (0xff1dd1a1), Colour (0xffff6bcb), Colour (0xffa3e048) };
}

class NineEditor;

//------------------------------------------------------------------ potard (dessin du potard de PreMix, nhrack)
class Knob : public juce::Component
{
public:
    Knob (NineEditor& e, int module, juce::String id, juce::String label, bool bipolar, bool big);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void tick();

    juce::RangedAudioParameter* param() const;
    juce::Colour colour() const;
    bool isOff() const;
    juce::Point<float> centre() const;
    float ring() const;

    int module;                      // -1 = TRIM (paramètre de 509)
    juce::String id, label;
    bool bipolar, big;
    std::function<juce::String (float)> format;
    std::function<void (float)> onChange;        // réglage changé à la souris (valeur réelle)
    std::function<float (float)> displayNorm;    // position affichée (normalisée) si différente du paramètre
private:
    NineEditor& ed;
    float shown = -1.0f, dragStart = 0.0f;
    bool dragging = false;
};

//------------------------------------------------------------------ écrans
class Screen : public juce::Component
{
public:
    Screen (NineEditor& e, int module) : ed (e), module (module) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void tick();
private:
    void paintPre (juce::Graphics&, float s);
    void paintComp (juce::Graphics&, float s);
    void paintEq (juce::Graphics&, float s);
    void paintLim (juce::Graphics&, float s);
    float eqX (double f) const;
    double eqF (float x) const;
    float eqY (double db) const;
    double bandDb (int b, double f) const;
    NineEditor& ed;
    const int module;
    // PreMix
    float heat = 0.0f;
    // CompMix (aiguille du VU, balistique d'Anode)
    float vuPos = 0.0f, vuVel = 0.0f, lamp = 1.0f, needleDeg = -44.0f;
    // LMix
    std::vector<LmixProcessor::HistPoint> hist;
    int histPos = 0;
    float grMaxShown = 0.0f;
    // QMix
    int dragBand = -1;
    // ne redessiner que si l'affichage change
    double lastSig = -1.0;
    juce::Image vuBase; int vuBaseW = 0;
};

//------------------------------------------------------------------ vumètres d'entrée / de sortie
class MeterCol : public juce::Component
{
public:
    MeterCol (NineEditor& e, bool out) : ed (e), isOut (out) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void tick();
private:
    NineEditor& ed;
    const bool isOut;
    float lv[2] { -100.0f, -100.0f }, hold[2] { -100.0f, -100.0f }, peakHold = -100.0f;
    double holdT[2] {}, peakT = 0.0;
    float readout = -100.0f;
    double lastSig = -1.0;
};

//==============================================================================
class NineEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit NineEditor (NineProcessor&);
    ~NineEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;

    float sc() const { return (float) getWidth() / (float) ui::kW; }
    juce::Font font (int w, float h, float kern = 0.0f) const;
    float glow() const { return 0.25f + 0.25f * (float) proc.glowIdx.load(); }
    juce::Colour modColour (int m) const { return proc.value (m, "power") > 0.5f ? ui::accent[m] : ui::off; }
    int slotOf (int m) const;
    juce::Rectangle<float> modRect (int slot) const;   // en unités de maquette

    void showParamMenu (int module, const juce::String& id, const juce::String& title);
    void showStatus (const juce::String& s) { status = s; statusTime = juce::Time::getMillisecondCounterHiRes() * 0.001; }
    void beginEdit() { proc.pushUndo(); proc.presetDirty = true; }

    NineProcessor& proc;
    nhrack::Look look;
    juce::Image face;                       // face anodisée des potards
    juce::Image vuDark, vuLit, mechOff, mechOn;
    juce::Image bgCache;                       // châssis + ombres + faces des modules (rendu une fois par taille)
    void renderBackground();
    std::unique_ptr<juce::Drawable> logo;
    NineMenu::Fonts fonts;
    juce::Typeface::Ptr mono;
    NineMenu::MenuLnf menuLnf;

private:
    void timerCallback() override;
    void layoutModules();
    void paintModule (juce::Graphics&, int slot, float s);
    void paintTopBar (juce::Graphics&, float s);
    void showMainMenu();
    void showPresetMenu();
    void showModuleMenu (int m);
    void savePreset();
    void loadPreset();
    void setScaleIndex (int idx);
    static int scaleWidth (int idx);               // largeur de la fenetre a chaque taille du menu
    void useSoftwareRenderer();
    void trackHostWindow();
    juce::PopupMenu::Options menuAt() const { return juce::PopupMenu::Options().withMousePosition(); }

    // zones cliquables (unités de maquette)
    struct Hit { int kind; int module; int index; juce::Rectangle<float> r; };
    enum HitKind { hPower, hSeg, hGrip, hUndo, hRedo, hA, hB, hOs, hGear, hPrev, hNext, hPreset };
    std::vector<Hit> hits() const;
    juce::Rectangle<float> segRect (int slot, int row, int i, int n) const;
    struct SegDef { juce::StringArray items; bool toggles; };
    SegDef segDef (int m, int row) const;
    int  segActive (int m, int row, int i) const;
    void segClick (int m, int row, int i);
    void segMenu (int m, int row, int i);

    std::vector<std::unique_ptr<Knob>> knobs;
    std::unique_ptr<Knob> trimIn, trimOut;
    std::unique_ptr<Screen> screens[NineProcessor::kMods];
    MeterCol meterIn { *this, false }, meterOut { *this, true };

    juce::String status;

    juce::String lastStatusDrawn;      // texte affiché au dernier dessin (redessin quand il change)
    double statusTime = -10.0;
    float statusAlpha = 0.0f;
    std::vector<float> lastVals;
    int lastLoadSerial = 0, lastPresetSerial = 0;
    std::array<int, NineProcessor::kMods> shownOrder {};
    int dragSlot = -1, dropSlot = -1;
    float dragX = 0.0f;
    int lastGlow = -1;
    float powerGlow[NineProcessor::kMods] {};

    wiga::WindowMinSize hostLock;
    nhsize::SizeKeeper sizeKeeper;
    void* lastPeer = nullptr;
    double lastRendererCheck = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NineEditor)
};
