#pragma once
#include <juce_core/juce_core.h>
#include <map>
#include <memory>

//==============================================================================
// NINE HANDS | DSP (fichier commun, dec. 2026) : reglages d'un plugin communs a toutes ses fenetres (settings.xml) :
// taille par defaut, Glow, dossier des presets.
//  - valeurs gardees en memoire et relues seulement quand le fichier a change : un fichier momentanement illisible
//    (en cours d'ecriture par une autre fenetre, antivirus, disque occupe) ne fait jamais revenir aux valeurs d'origine ;
//  - chaque ecriture repart du fichier tel qu'il est (les autres reglages sont gardes), puis elle est relue et refaite si besoin.
//==============================================================================
namespace NineHandsSettings
{
    class Store
    {
    public:
        explicit Store (const juce::File& f) : file (f) {}

        juce::String get (const juce::String& key, const juce::String& fallback)
        {
            const juce::ScopedLock sl (lock);
            refresh();
            return xml != nullptr && xml->hasAttribute (key) ? xml->getStringAttribute (key) : fallback;
        }

        // value vide = reglage retire du fichier
        bool set (const juce::String& key, const juce::String& value)
        {
            const juce::ScopedLock sl (lock);
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                auto x = read (5);
                if (x == nullptr) x = xml != nullptr ? std::make_unique<juce::XmlElement> (*xml)        // illisible : dernieres valeurs connues
                                                     : std::make_unique<juce::XmlElement> ("NineHandsSettings");
                if (value.isEmpty()) x->removeAttribute (key); else x->setAttribute (key, value);
                if (write (std::move (x))) return true;
                juce::Thread::sleep (25);
            }
            return false;
        }

        // tout le fichier (elements enfants compris) : copie a modifier, puis replace()
        std::unique_ptr<juce::XmlElement> copy()
        {
            const juce::ScopedLock sl (lock);
            refresh();
            return xml != nullptr ? std::make_unique<juce::XmlElement> (*xml) : std::make_unique<juce::XmlElement> ("NineHandsSettings");
        }
        bool replace (const juce::XmlElement& x)
        {
            const juce::ScopedLock sl (lock);
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                if (write (std::make_unique<juce::XmlElement> (x))) return true;
                juce::Thread::sleep (25);
            }
            return false;
        }

    private:
        // ecrit, puis relit pour verifier ; la session garde le choix dans tous les cas
        bool write (std::unique_ptr<juce::XmlElement> x)
        {
            file.getParentDirectory().createDirectory();
            if (! x->writeTo (file)) overwrite (*x);                                                    // remplacement refuse : ecriture directe
            const auto back = read (2);
            const bool ok = back != nullptr && back->isEquivalentTo (x.get(), true);
            xml = std::move (x);
            stamp();
            return ok;
        }
        void refresh()
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (xml != nullptr && now - lastCheckMs < 400.0) return;
            lastCheckMs = now;
            if (! file.existsAsFile()) { if (xml == nullptr) xml = std::make_unique<juce::XmlElement> ("NineHandsSettings"); return; }
            if (xml != nullptr && file.getLastModificationTime() == fileTime && file.getSize() == fileSize) return;
            if (auto x = read (xml == nullptr ? 6 : 1)) { xml = std::move (x); stamp(); }
        }
        std::unique_ptr<juce::XmlElement> read (int tries) const
        {
            for (int i = 0; i < tries && file.existsAsFile(); ++i)
            {
                if (i > 0) juce::Thread::sleep (15);
                if (auto x = juce::XmlDocument::parse (file)) return x;
            }
            return {};
        }
        void overwrite (const juce::XmlElement& x) const
        {
            juce::FileOutputStream os (file);
            if (os.openedOk()) { os.setPosition (0); os.truncate(); x.writeTo (os); os.flush(); }
        }
        void stamp() { fileTime = file.getLastModificationTime(); fileSize = file.getSize(); }

        juce::File file;
        juce::CriticalSection lock;
        std::unique_ptr<juce::XmlElement> xml;
        juce::Time fileTime;
        juce::int64 fileSize = -1;
        double lastCheckMs = -1.0e9;
    };

    // un seul acces par fichier pour toutes les fenetres du plugin
    inline Store& store (const juce::File& f)
    {
        static juce::CriticalSection lock;
        static std::map<juce::String, std::unique_ptr<Store>> all;
        const juce::ScopedLock sl (lock);
        auto& s = all[f.getFullPathName()];
        if (s == nullptr) s = std::make_unique<Store> (f);
        return *s;
    }

    inline juce::String getString (const juce::File& f, const juce::String& key, const juce::String& fallback = {}) { return store (f).get (key, fallback); }
    inline bool setString (const juce::File& f, const juce::String& key, const juce::String& v)                      { return store (f).set (key, v); }
    inline std::unique_ptr<juce::XmlElement> copy (const juce::File& f)                                             { return store (f).copy(); }
    inline bool replace (const juce::File& f, const juce::XmlElement& x)                                            { return store (f).replace (x); }

    // nom choisi dans une fenetre d'enregistrement : l'extension est ajoutee, un point dans le nom est garde (« Mix 1.5 »)
    inline juce::File withExtension (const juce::File& f, const juce::String& ext) { return f.hasFileExtension (ext) ? f : f.getSiblingFile (f.getFileName() + "." + ext); }
    inline int getInt (const juce::File& f, const juce::String& key, int fallback)                                  { return store (f).get (key, juce::String (fallback)).getIntValue(); }
    inline bool setInt (const juce::File& f, const juce::String& key, int v)                                        { return store (f).set (key, juce::String (v)); }
}
