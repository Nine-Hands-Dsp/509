#pragma once
#include "NineHandsSettings.h"
#include "NineHandsSize.h"
#include "NineHandsWindowTools.h"

//==============================================================================
// NINE HANDS | DSP : reglages d'un plugin rack communs a toutes ses fenetres (taille par defaut...) :
//   Windows : %APPDATA%\Nine Hands DSP\<Plugin>\settings.xml
//   macOS   : ~/Library/Application Support/Nine Hands DSP/<Plugin>/settings.xml
// La taille des fenetres est geree par NineHandsSize.h, comme sur les pedales.
//==============================================================================
namespace nhsize
{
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
}
