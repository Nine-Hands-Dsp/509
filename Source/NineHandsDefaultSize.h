#pragma once
#include "NineHandsSettings.h"
#include "NineHandsWindowTools.h"

//==============================================================================
// NINE HANDS | DSP : taille par defaut des fenetres (plugins rack), comme sur les pedales.
// Clic droit > Plugin size > Default size : choix commun a toutes les instances du plugin, applique tout de suite a
// toutes ses fenetres ouvertes, enregistre dans
//   Windows : %APPDATA%\Nine Hands DSP\<Plugin>\settings.xml
//   macOS   : ~/Library/Application Support/Nine Hands DSP/<Plugin>/settings.xml
// (meme fichier et meme attribut « defaultSize » que WigaWindowSize.h des pedales).
// La taille choisie dans le menu d'une instance (indice 0..n-1) reste valable pour elle pendant la session ; -1 = suit la
// taille par defaut. Elle n'est ni enregistree dans le projet ni changee par un rappel d'etat.
//==============================================================================
namespace nhsize
{
    constexpr int idDefault = 7021;      // 7021..7023 : sous-menu « Default size » (plage 7000-7199 reservee)

    using SizeKeeper = NineHandsWindow::SizeKeeper;

    inline juce::File file (const juce::String& plugin)
    {
        const auto uad = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        const auto base = uad.getChildFile ("Application Support");
       #else
        const auto base = uad;
       #endif
        return base.getChildFile ("Nine Hands DSP").getChildFile (plugin).getChildFile ("settings.xml");
    }

    inline int defaultIndex (const juce::String& plugin, int numSizes)
    {
        return juce::jlimit (0, juce::jmax (0, numSizes - 1), NineHandsSettings::getInt (file (plugin), "defaultSize", 0));
    }

    inline void setDefaultIndex (const juce::String& plugin, int idx)
    {
        NineHandsSettings::setInt (file (plugin), "defaultSize", juce::jmax (0, idx));
    }

    // taille d'ouverture : celle de l'instance, sinon la taille par defaut du plugin
    inline int openIndex (const juce::String& plugin, int instanceIdx, int numSizes)
    {
        return (instanceIdx >= 0 && instanceIdx < numSizes) ? instanceIdx : defaultIndex (plugin, numSizes);
    }
}
