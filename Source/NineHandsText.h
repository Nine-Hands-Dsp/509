// Textes des réglages montrés par le DAW (NINE HANDS | DSP) : valeurs arrondies avec leur unité, et relues quand on tape
// une valeur au clavier (« 60 % », « 60 », « 0,25 s », « 250 ms », « -6 dB »...).
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <functional>

namespace NineHandsText
{
    using Attr = juce::AudioParameterFloatAttributes;

    // nombre au début d'un texte (virgule acceptée) ; def si le texte n'en contient pas
    inline float number (const juce::String& t, float def = 0.0f)
    {
        const auto s = t.replaceCharacter (',', '.').replace (juce::String::charToString ((juce::juce_wchar) 0x2212), "-").retainCharacters ("0123456789.+-");
        return s.containsAnyOf ("0123456789") ? s.getFloatValue() : def;
    }

    // jamais « -0.0 »
    inline juce::String fixed (double v, int decimals, bool plus = false)
    {
        const double k = std::pow (10.0, decimals), r = std::round (v * k) / k;
        if (r == 0.0) return decimals > 0 ? juce::String (0.0, decimals) : juce::String ("0");
        return (plus && r > 0.0 ? "+" : "") + (decimals > 0 ? juce::String (r, decimals) : juce::String ((int) std::lround (r)));
    }

    inline Attr with (std::function<juce::String (float)> toText, std::function<float (const juce::String&)> fromText)
    {
        return Attr().withStringFromValueFunction ([toText] (float v, int) { return toText (v); })
                     .withValueFromStringFunction ([fromText] (const juce::String& t) { return fromText (t); });
    }

    // valeur de 0 à 1 montrée en %
    inline Attr percent01 (float full = 1.0f)
    {
        return with ([full] (float v) { return fixed (v / full * 100.0, 0) + " %"; }, [full] (const juce::String& t) { return number (t) * 0.01f * full; });
    }

    // valeur déjà dans son unité (dB, %, BPM, demi-tons...)
    inline Attr unit (const juce::String& u, int decimals, bool plus = false)
    {
        return with ([u, decimals, plus] (float v) { return fixed (v, decimals, plus) + (u.isNotEmpty() ? " " + u : juce::String()); },
                     [] (const juce::String& t) { return number (t); });
    }

    // durée enregistrée en secondes : « 40 ms », « 1.25 s ». Sans unité, un nombre plus grand que la course est en ms.
    inline juce::String seconds (double v) { return v < 0.9995 ? (v < 0.00995 && v >= 0.00005 ? fixed (v * 1000.0, 1) : fixed (v * 1000.0, 0)) + " ms" : fixed (v, 2) + " s"; }
    inline Attr time (float maxSeconds)
    {
        return with ([] (float v) { return seconds (v); }, [maxSeconds] (const juce::String& t)
        {
            const float n = number (t);
            return t.containsIgnoreCase ("ms") ? n * 0.001f : t.containsIgnoreCase ("s") ? n : n > maxSeconds ? n * 0.001f : n;
        });
    }

    // fréquence en Hz : « 74.0 Hz », « 201 Hz », « 1.49 kHz »
    inline juce::String hertz (double v)
    {
        return v >= 999.5 ? fixed (v / 1000.0, v >= 9995.0 ? 1 : 2) + " kHz" : fixed (v, v < 99.95 ? 1 : 0) + " Hz";
    }
    inline float hertz (const juce::String& t) { return number (t) * (t.containsIgnoreCase ("k") ? 1000.0f : 1.0f); }
}
