# 509 — NINE HANDS | DSP

Tranche de console VST3 (Windows et macOS) au format série 500 : PreMix, CompMix, QMix et LMix réunis dans un même châssis, avec leurs moteurs d'origine, dans l'ordre de votre choix.

<p align="center">
  <a href="https://github.com/Nine-Hands-Dsp/509/releases/latest/download/509-VST3-Windows.zip"><img alt="Télécharger pour Windows" src="https://img.shields.io/badge/%E2%AC%87%20T%C3%A9l%C3%A9charger-Windows-0078D6?style=for-the-badge"></a>
  <a href="https://github.com/Nine-Hands-Dsp/509/releases/latest/download/509-VST3-macOS.zip"><img alt="Télécharger pour macOS" src="https://img.shields.io/badge/%E2%AC%87%20T%C3%A9l%C3%A9charger-macOS-111111?style=for-the-badge&logo=apple&logoColor=white"></a>
  <br>
  <a href="https://github.com/Nine-Hands-Dsp/509/releases/latest/download/509-Notice.pdf"><img alt="Télécharger la notice (PDF)" src="https://img.shields.io/badge/%F0%9F%93%96%20Notice-PDF-919496?style=for-the-badge"></a>
  <br>
  <a href="https://github.com/Nine-Hands-Dsp/509/releases/latest"><img alt="Dernière version" src="https://img.shields.io/github/v/release/Nine-Hands-Dsp/509?label=derni%C3%A8re%20version&color=ffb24a"></a>
</p>

## Les quatre modules

- **PreMix** (préampli de console) : six consoles en accès direct (Tube, Transistor, Op-Amp, Neve VR Legend, SSL 4000 G, Digital), DRIVE, LOW, HIGH, HPF et OUTPUT. L'écran affiche la console choisie et la saturation.
- **CompMix** (compresseur optique façon LA-2A) : PEAK REDUCTION, GAIN, MIX, filtre du sidechain et OUTPUT, modes COMP / LIMIT et multibande. La réduction de gain s'affiche sur le VU-mètre d'Anode.
- **QMix** (égaliseur) : quatre bandes (LOW, L-MID, H-MID, HIGH), chacune avec FREQ, GAIN, Q et DYN (égalisation dynamique). Caractère Clean, SSL 4000 G ou Neve VR. Sur l'écran, on choisit une bande en cliquant sur son point et on règle sa fréquence et son gain en le faisant glisser.
- **LMix** (limiteur true peak) : GAIN, CEILING, RELEASE, LOOKAHEAD et LINK, styles Clean, Punch, Loud et Modern (les 8 styles sont dans le menu du module). TRUE PEAK et AUTO REL. sont commutables. L'écran affiche l'historique de l'entrée, de la sortie et de la réduction de gain.

## Fonctions de la tranche

- **Ordre libre** : on fait glisser un module par sa poignée (les six points à côté de son nom).
- **Marche / arrêt** de chaque module : le module éteint passe en gris, son VU s'éteint. Après 250 ms, il est mis en veille et ne consomme plus rien (remplacé par un retard exact de sa latence), puis il est réveillé sans clic.
- **Sans clic** : changement d'ordre, presets, A/B, annuler et suréchantillonnage passent par un très court silence.
- **TRIM** d'entrée et de sortie, vumètres crête avec maintien, voyants d'écrêtage (un clic les éteint) et sonie court terme (LUFS) en sortie.
- **Presets** de tranche (Default, Bus master · Rock moderne, Voix pop, Basse ronde, Batterie punchy, Master doux), sauvegarde de vos presets dans `Documents/NINE HANDS DSP/509 Presets`.
- **A / B**, annuler / rétablir.
- **Suréchantillonnage** 1× ou 4× pour toute la tranche (bouton OS).
- **Automation** : tous les réglages sont visibles dans le DAW.
- **MIDI Learn** sur tous les potards et boutons (clic droit), aucun CC par défaut.
- **Affichage** : fenêtre de 60 à 100 %, réglage Glow.

## Installation

Les boutons ci-dessus téléchargent toujours la dernière version.

- **Windows** : décompresser et copier `509.vst3` dans `C:\Program Files\Common Files\VST3`.
- **macOS** : décompresser et copier `509.vst3` dans `~/Library/Audio/Plug-Ins/VST3` (le plugin est signé ad hoc ; au premier lancement, autoriser si besoin dans Réglages Système > Confidentialité et sécurité).

Dans Reaper, le plugin apparaît sous le nom **509 (NINE HANDS | DSP)**.

## Compilation

JUCE 8.0.15 (récupéré par CMake) :

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Les moteurs sont ceux des dépôts PreMix, CompMix, QMix et LMix (dossier `engines/`), sans leurs fenêtres. `tools/render` compile 509 sous Linux, fait passer de la musique de test dans la chaîne (crêtes, sonie, latence, état) et exporte des captures de la fenêtre ; `NineRender analyse` vérifie l'alignement des latences à l'échantillon près, la charge processeur de chaque module, les clics de chaque transition, la veille, la qualité audio (distorsion, repliement, bruit, réponse) et les cas extrêmes.
