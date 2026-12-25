#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "NineHandsSize.h"

//==============================================================================
// NINE HANDS | DSP (fichier commun, dec. 2026) : outils de fenetre des pedales et des racks.
//  - centredOn : menu des presets centre sur sa barre ;
//  - taille des fenetres : voir NineHandsSize.h.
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
}
