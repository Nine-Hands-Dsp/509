#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>
#include <vector>
#include "NineHandsSettings.h"
#include "WindowMinSize.h"

//==============================================================================
// NINE HANDS | DSP (fichier commun, dec. 2026) : taille des fenetres, meme regle pour tous les VST.
//  - taille par defaut : une par plugin (« This Plugin ») et une generale (« All My Plugins ») ; la derniere choisie gagne ;
//  - taille changee dans une fenetre (menu « Plugin Size », coin ou bord tire a la souris) : gardee pour cette fenetre, a la
//    taille exacte, et enregistree avec le projet ;
//  - une nouvelle taille par defaut s'applique a toutes les fenetres, meme a celles changees avant (la derniere choisie
//    gagne), dans tous les projets ;
//  - un rappel de preset, une annulation ou un changement de reglages ne change jamais la taille d'une fenetre.
//==============================================================================
namespace NineHandsSize
{
    using namespace juce;

    constexpr int idSize = 7001, idDefault = 7021, idAll = 7031;         // plage 7000-7199 reservee aux menus communs
    constexpr int allPercents[] = { 60, 75, 100 };

    // reglages communs a tous les VST NINE HANDS | DSP :
    //   Windows : %APPDATA%\Nine Hands DSP\All Plugins\settings.xml
    //   macOS   : ~/Library/Application Support/Nine Hands DSP/All Plugins/settings.xml
    inline File allFile()
    {
        auto base = File::getSpecialLocation (File::userApplicationDataDirectory);
       #if JUCE_MAC
        base = base.getChildFile ("Application Support");
       #endif
        return base.getChildFile ("Nine Hands DSP").getChildFile ("All Plugins").getChildFile ("settings.xml");
    }

    // bouton de la souris enfonce en ce moment (remplacable par les outils de controle)
    inline bool (*mouseButtonDown)() = [] { return ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown(); };
    // pointeur sur le bord ou le coin de la fenetre
    inline bool (*pointerOnEdge) (const Component&) = [] (const Component& c)
    {
        const auto r = c.getScreenBounds();
        const auto p = Desktop::getMousePosition();
        return r.expanded (60).contains (p) && ! r.reduced (60).contains (p);
    };

    //==========================================================================
    // Taille choisie pour une seule fenetre (membre du processeur) ; 0 = la fenetre suit la taille par defaut.
    class OwnSize
    {
    public:
        int   size() const noexcept                 { return px.load(); }
        int64 chosenAt() const noexcept             { return at.load(); }
        void  choose (int newSize, int64 when)      { at = when; px = newSize; known = true; }
        void  clear()                               { px = 0; at = 0; known = true; }
        void  editorOpened()                        { known = true; }

        // etat enregistre avec le projet (balise racine)
        void save (XmlElement& state) const
        {
            if (px.load() > 0)
            {
                state.setAttribute ("windowSize", px.load());
                state.setAttribute ("windowSizeAt", String (at.load()));
            }
            else
            {
                state.removeAttribute ("windowSize");
                state.removeAttribute ("windowSizeAt");
            }
        }

        void save (ValueTree& state) const
        {
            if (px.load() > 0)
            {
                state.setProperty ("windowSize", px.load(), nullptr);
                state.setProperty ("windowSizeAt", at.load(), nullptr);
            }
            else
            {
                state.removeProperty ("windowSize", nullptr);
                state.removeProperty ("windowSizeAt", nullptr);
            }
        }

        // seul le premier etat recu par l'instance (ouverture du projet) donne sa taille : jamais un rappel de preset
        void load (const XmlElement& state) { take (state.getIntAttribute ("windowSize", 0), state.getStringAttribute ("windowSizeAt").getLargeIntValue()); }
        void load (const ValueTree& state)  { take ((int) state.getProperty ("windowSize", 0), (int64) state.getProperty ("windowSizeAt", 0)); }

    private:
        void take (int savedSize, int64 savedAt)
        {
            if (known.exchange (true) || savedSize <= 0) return;
            at = jlimit ((int64) 1, Time::currentTimeMillis(), savedAt);
            px = savedSize;
        }

        std::atomic<int>   px { 0 };
        std::atomic<int64> at { 0 };
        std::atomic<bool>  known { false };
    };

    struct Step { int percent, size; };        // « 75 % » et la hauteur (ou la largeur) de la fenetre a cette taille

    //==========================================================================
    // Taille de la fenetre (membre de l'editeur) : open() dans le constructeur, tick() dans le timer, menu() et handle()
    // pour le clic droit.
    class SizeKeeper : private ComponentListener
    {
    public:
        enum Measure { byHeight, byWidth };
        int firstIndex = 0;             // valeur de « defaultSize » dans settings.xml pour la plus petite taille du menu

        SizeKeeper() = default;
        ~SizeKeeper() override { if (ed != nullptr) ed->removeComponentListener (this); }

        // A appeler une fois, a la fin du constructeur de l'editeur : la fenetre s'ouvre tout de suite a sa taille.
        // settingsFile : settings.xml du plugin ; steps : tailles du menu, de la plus petite a la plus grande ; biggest : plus
        // grande taille possible a la souris ; setter (n) : donne la hauteur (ou la largeur) n a l'editeur.
        void open (AudioProcessorEditor& editor, const File& settingsFile, OwnSize& ownSize, std::vector<Step> sizes, int biggest,
                   std::function<void (int)> setter, Measure how = byHeight)
        {
            ed = &editor; file = settingsFile; own = &ownSize; steps = std::move (sizes); maxSize = biggest; apply = std::move (setter); measure = how;
            own->editorOpened();
            last = wanted();
            give (last);
            seen = current();
            ed->addComponentListener (this);
        }

        // taille voulue : celle choisie pour cette fenetre si c'est le dernier choix fait, sinon la taille par defaut
        int wanted() const
        {
            const auto def = defaults();
            if (own->size() > 0 && own->chosenAt() > def.at) return jlimit (steps.front().size, jmax (steps.front().size, maxSize), own->size());
            return steps[(size_t) def.index].size;
        }

        // pause : la fenetre n'est pas a sa taille normale (plein ecran du plugin)
        void tick (bool pause = false)
        {
            if (ed == nullptr) return;
            const double now = Time::getMillisecondCounterHiRes();
            if (pause || ! ed->isShowing()) { shown = dragged = false; return; }
            const int cur = current();
            if (! shown) { shown = true; released = false; restart (wanted(), now); }
            if (! released && ! mouseButtonDown()) released = true;                                     // clic qui a ouvert la fenetre : termine

            if (dragged)                                            // coin ou bord tire a la souris : la taille est gardee au relachement
            {
                if (mouseButtonDown() || now - changedMs < 120.0) return;
                dragged = false;
                steady = true;
                dragEndMs = now;
                if (! hostMaximized()) keep (cur);
                last = wanted();
                return;
            }
            if (now - lastTickMs < 90.0) return;
            const bool fluid = now - lastTickMs < 300.0;            // l'hote n'est plus occupe a ouvrir le projet
            lastTickMs = now;

            // une taille par defaut a ete choisie depuis : elle gagne (elle gagnera aussi a la prochaine ouverture du projet,
            // qui n'est donc pas a enregistrer pour autant)
            if (own->size() > 0 && own->chosenAt() <= defaults().at) own->clear();
            const int want = wanted();
            if (want != last) restart (want, now);
            if (std::abs (cur - want) <= 2)
            {
                good = fluid ? good + 1 : 0;
                if (good >= 6 || now - startedMs > 8000.0) steady = true;   // ouverture finie : l'hote ne change plus la taille
                return;
            }
            good = 0;
            if (steady || mouseButtonDown() || hostMaximized()) return;     // taille donnee ensuite par l'hote : on n'insiste pas
            if (now - lastTryMs < 150.0) return;
            if (tries >= 4) { steady = true; return; }
            ++tries; lastTryMs = now;
            give (want);
        }

        // taille imposee par l'ecran ou par l'hote (plein ecran, ecran trop petit) : ce n'est pas un choix, elle n'est pas gardee
        template <typename Change> void notAChoice (Change&& change)
        {
            const ScopedValueSetter<bool> svs (giving, true);
            change();
        }

        PopupMenu menu() const
        {
            const auto def = defaults();
            const int chosen = wanted(), all = NineHandsSettings::getInt (allFile(), "defaultPercent", 0);
            PopupMenu sizes, choice;
            choice.addSectionHeader ("This Plugin");
            for (int i = 0; i < (int) steps.size(); ++i)
            {
                const auto& s = steps[(size_t) i];
                const auto name = String (s.percent) + " %";
                sizes.addItem (idSize + i, name + (i == def.index ? "  (Default)" : ""), true, std::abs (chosen - s.size) <= 2);
                choice.addItem (idDefault + i, name, true, i == def.index);
            }
            choice.addSeparator();
            choice.addSectionHeader ("All My Plugins");
            for (int i = 0; i < numElementsInArray (allPercents); ++i)
                choice.addItem (idAll + i, String (allPercents[i]) + " %", true, allPercents[i] == all);
            sizes.addSeparator();
            sizes.addSubMenu ("Default Size", choice);
            return sizes;
        }

        // r = resultat du menu ; true si c'est un choix de taille (deja applique a la fenetre)
        bool handle (int r)
        {
            const int n = (int) steps.size();
            if (r >= idSize && r < idSize + n) keep (steps[(size_t) (r - idSize)].size);
            else if (r >= idDefault && r < idDefault + n) chooseDefault (file, "defaultSize", r - idDefault + firstIndex);
            else if (r >= idAll && r < idAll + numElementsInArray (allPercents)) chooseDefault (allFile(), "defaultPercent", allPercents[r - idAll]);
            else return false;
            restart (wanted(), Time::getMillisecondCounterHiRes());
            if (std::abs (current() - last) > 2) give (last);
            return true;
        }

    private:
        struct Default { int index = 0; int64 at = 0; };

        static int64 readAt (const File& f) { return NineHandsSettings::getString (f, "defaultSizeAt", "0").getLargeIntValue(); }

        // taille par defaut du moment : celle du plugin ou la generale, la derniere choisie
        Default defaults() const
        {
            const int   mine = NineHandsSettings::getInt (file, "defaultSize", -1), all = NineHandsSettings::getInt (allFile(), "defaultPercent", 0);
            const int64 mineAt = readAt (file), allAt = readAt (allFile());
            if (all > 0 && (mine < 0 || allAt > mineAt))
            {
                int best = 0;
                for (int i = 1; i < (int) steps.size(); ++i)
                    if (std::abs (steps[(size_t) i].percent - all) < std::abs (steps[(size_t) best].percent - all)) best = i;
                return { best, allAt };
            }
            if (mine >= 0) return { jlimit (0, (int) steps.size() - 1, mine - firstIndex), mineAt };
            return {};
        }

        void chooseDefault (const File& f, const char* key, int value)
        {
            const int64 when = jmax (Time::currentTimeMillis(), readAt (file) + 1, readAt (allFile()) + 1, own->chosenAt() + 1);
            auto x = NineHandsSettings::copy (f);
            x->setAttribute (key, value);
            x->setAttribute ("defaultSizeAt", String (when));
            NineHandsSettings::replace (f, *x);
            own->clear();
        }

        // taille choisie pour cette fenetre ; egale a la taille par defaut : la fenetre la suit de nouveau
        void keep (int n)
        {
            const auto def = defaults();
            if (std::abs (n - steps[(size_t) def.index].size) <= 2) own->clear();
            else own->choose (n, jmax (Time::currentTimeMillis(), def.at + 1));
            projectChanged();
        }

        void projectChanged() { ed->processor.updateHostDisplay (AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true)); }

        void componentMovedOrResized (Component&, bool, bool wasResized) override
        {
            const int before = seen;
            seen = current();
            if (! wasResized || seen == before) return;             // l'autre dimension seulement (panneau ouvert ou ferme) : pas un choix de taille
            changedMs = Time::getMillisecondCounterHiRes();
            if (! shown || giving) return;
            const bool ending = changedMs - dragEndMs < 700.0;                  // derniers mouvements recus apres le relachement
            if (ending || (released && mouseButtonDown() && (steady || pointerOnEdge (*ed)))) dragged = true;
        }

        bool hostMaximized() const
        {
            auto* peer = ed->getPeer();
            return peer != nullptr && wiga::WindowMinSize::windowMaximized (peer->getNativeHandle());
        }

        int  current() const                        { return measure == byWidth ? ed->getWidth() : ed->getHeight(); }
        void give (int n)                           { const ScopedValueSetter<bool> svs (giving, true); apply (n); }
        void restart (int want, double now)         { last = want; startedMs = now; lastTryMs = 0.0; tries = good = 0; steady = false; }

        AudioProcessorEditor* ed = nullptr;
        File file;
        OwnSize* own = nullptr;
        std::vector<Step> steps;
        int maxSize = 0, last = 0, tries = 0, seen = 0, good = 0;
        std::function<void (int)> apply;
        Measure measure = byHeight;
        double startedMs = 0.0, lastTickMs = 0.0, lastTryMs = 0.0, changedMs = 0.0, dragEndMs = -1.0e9;
        bool shown = false, released = false, steady = false, dragged = false, giving = false;

        JUCE_DECLARE_NON_COPYABLE (SizeKeeper)
    };

    //==========================================================================
    // Verrou de la fenetre de l'hote (WindowMinSize) : elle ne peut pas etre reduite sous la taille minimale du plugin, ni
    // agrandie au-dela de sa taille maximale. A appeler depuis parentHierarchyChanged() et le timer de l'editeur.
    // Rien n'est touche pendant l'ouverture : l'hote donne d'abord a sa fenetre une taille provisoire, et la changer a ce
    // moment-la lui ferait ramener le plugin a sa plus petite taille.
    class HostLock
    {
    public:
        void setLimits (int minW, int minH, int maxW, int maxH) { setMinimumSize (minW, minH); setMaximumSize (maxW, maxH); }
        void setMinimumSize (int w, int h)                      { mnW = w; mnH = h; lock.setMinimumSize (w, h); }
        void setMaximumSize (int w, int h)                      { lock.setMaximumSize (w, h); }

        void track (Component& editor)
        {
            auto* peer = editor.getPeer();
            if (peer == nullptr || ! editor.isShowing()) { detach(); return; }
            const double now = Time::getMillisecondCounterHiRes();
            if ((void*) peer != lastPeer) { detach(); lastPeer = (void*) peer; shownMs = now; }
            if (now - shownMs < 800.0) return;
            void* handle = peer->getNativeHandle();
            if (handle != nullptr && ! lock.isAttachedTo (handle))
            {
                lock.attach (handle, [top = Component::SafePointer<Component> (&peer->getComponent())] { return top != nullptr ? top->getWidth() : 0; });
                lock.enforceNow();
            }
            on = true;
            if (editor.getWidth() < mnW - 2 || editor.getHeight() < mnH - 2) lock.enforceNow();
        }
        void enforce()                                          { lock.enforceNow(); }
        void enforceNow()                                       { lock.enforceNow(); }
        void detach()                                           { lock.detach(); lastPeer = nullptr; on = false; }
        bool attached() const                                   { return on; }        // fenetre de l'hote ouverte et stable
        bool hostMaximized() const                              { return lock.hostMaximized(); }
        bool hostAvailableSize (int& w, int& h) const           { return lock.hostAvailableSize (w, h); }

    private:
        wiga::WindowMinSize lock;
        void* lastPeer = nullptr;
        double shownMs = 0.0;
        int mnW = 0, mnH = 0;
        bool on = false;
    };
}
