#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

//==============================================================================
// NINE HANDS | DSP (fichier commun, dec. 2026) : outils de fenetre des pedales et des racks.
//  - centredOn : menu des presets centre sur sa barre ;
//  - SizeKeeper : la fenetre garde la taille par defaut choisie.
//==============================================================================
namespace NineHandsWindow
{
    using namespace juce;

    //==========================================================================
    // Menu ouvert depuis une barre (barre de presets) : centre sur la barre, juste au-dessus ou juste au-dessous.
    // La largeur est calculee comme le fait JUCE (plus large des lignes, colonnes comprises si la liste depasse l'ecran).
    inline PopupMenu::Options centredOn (const PopupMenu& menu, LookAndFeel& lnf, Rectangle<int> barOnScreen, int gap = 5)
    {
        const PopupMenu::Options opt;
        const int border = lnf.getPopupMenuBorderSizeWithOptions (opt);
        Array<int> widths, heights;
        for (PopupMenu::MenuItemIterator it (menu); it.next();)
        {
            const auto& item = it.getItem();
            int w = 80, h = 16;
            if (item.isSectionHeader)                 lnf.getIdealPopupMenuSectionHeaderSizeWithOptions (item.text, -1, w, h, opt);
            else if (item.customComponent != nullptr) item.customComponent->getIdealSize (w, h);
            else                                      lnf.getIdealPopupMenuItemSizeWithOptions (item.shortcutKeyDescription.isEmpty() ? item.text : item.text + "   " + item.shortcutKeyDescription,
                                                                                                item.isSeparator, 0, w, h, opt);
            widths.add (w); heights.add (jlimit (1, 600, h));
        }
        const auto* display = Desktop::getInstance().getDisplays().getDisplayForPoint (barOnScreen.toFloat().getCentre());
        const auto screen = display != nullptr ? display->userBounds.toNearestInt() : barOnScreen.expanded (400);
        const int maxW = screen.getWidth() - 24, maxH = screen.getHeight() - 24, n = widths.size();
        int width = 0;
        for (int cols = 1; cols <= 7; ++cols)
        {
            const int per = (n + cols - 1) / cols;
            int total = 0, tallest = 0;
            for (int c = 0; c < cols; ++c)
            {
                int cw = 0, ch = 0;
                for (int i = c * per; i < jmin (n, (c + 1) * per); ++i) { cw = jmax (cw, widths[i]); ch += heights[i]; }
                total += jmin (maxW / jmax (1, cols - 2), cw + border * 2);
                tallest = jmax (tallest, ch);
            }
            if (cols > 1 && total > maxW) break;
            width = total;
            if (total > maxW / 2 || tallest < maxH) break;
        }
        return PopupMenu::Options().withTargetScreenArea ({ barOnScreen.getCentreX() - width / 2, barOnScreen.getY() - gap, width, barOnScreen.getHeight() + 2 * gap })
                                   .withMinimumWidth (width);
    }

    // Taille de la fenetre tenue par l'editeur, a appeler dans son timer :
    //  - a l'ouverture (2 s), si l'hote remet une autre taille que celle demandee, elle est redemandee (3 fois au plus,
    //    jamais pendant un geste de la souris) ;
    //  - ensuite, une fenetre qui suit la taille par defaut prend la nouvelle des qu'elle est choisie dans une autre fenetre ;
    //    une fenetre tiree a la main garde sa taille.
    class SizeKeeper
    {
    public:
        // current : hauteur (ou largeur) de l'editeur ; wanted() : celle de la taille choisie ; apply (h) la redemande
        template <typename Wanted, typename Apply>
        void tick (Component& editor, int current, Wanted&& wantedSize, Apply&& apply)
        {
            const double now = Time::getMillisecondCounterHiRes();
            if (! editor.isShowing()) { openedMs = 0.0; return; }
            if (now - lastTickMs < 90.0) return;
            lastTickMs = now;
            const int wanted = wantedSize();
            if (openedMs <= 0.0) { openedMs = now; last = wanted; seen = current; tries = drags = 0; byHand = false; }
            const bool moved = current != seen;
            seen = current;
            if (std::abs (current - wanted) <= 2) { last = wanted; byHand = false; drags = 0; return; }
            if (ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())      // coin tire a la souris : on n'y touche pas
            {
                if (moved && ++drags >= 2) byHand = true;
                return;
            }
            if (wanted != last)                                     // la taille par defaut vient de changer
            {
                const bool follows = ! byHand && std::abs (current - last) <= 2;
                last = wanted;
                if (follows) apply (wanted); else byHand = true;
                return;
            }
            if (byHand || now - openedMs > 2000.0 || tries >= 3) { byHand = true; return; }
            ++tries;
            apply (wanted);
        }
    private:
        double openedMs = 0.0, lastTickMs = 0.0;
        int last = 0, seen = 0, tries = 0, drags = 0;
        bool byHand = false;
    };
}
