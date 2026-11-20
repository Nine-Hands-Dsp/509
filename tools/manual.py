# 509 (NINE HANDS | DSP) - notice PDF en français, illustrée avec le rendu réel du plugin (tools/render).
# Usage : python3 tools/manual.py <dossier des captures (sortie de tools/render)> <fichier PDF de sortie>
import os, sys, re, subprocess
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.lib import colors
from reportlab.lib.styles import ParagraphStyle
from reportlab.platypus import (BaseDocTemplate, PageTemplate, NextPageTemplate, Frame, Paragraph, Spacer, Image as RLImage,
                                Table, TableStyle, PageBreak, KeepTogether, CondPageBreak)
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHOTS = sys.argv[1]
OUT = sys.argv[2]
VERSION = re.search(r"project\(Nine509 VERSION ([0-9.]+)\)", open(os.path.join(ROOT, "CMakeLists.txt")).read()).group(1)
TMP = os.path.join(os.path.dirname(os.path.abspath(OUT)), "notice_tmp")
os.makedirs(TMP, exist_ok=True)

FN = os.path.join(ROOT, "tools", "fonts_notice")
for n, f in (("Pop", "Poppins-Regular"), ("PopL", "Poppins-Light"), ("PopM", "Poppins-Medium"), ("PopB", "Poppins-Bold"), ("Title", "BarlowCondensed-ExtraBold")):
    pdfmetrics.registerFont(TTFont(n, os.path.join(FN, f + ".ttf")))

ACC = colors.HexColor("#D9891F"); ACC_L = colors.HexColor("#FFB24A")      # ambre de 509 (couleur de PreMix)
DARK = colors.HexColor("#1A1C22"); GREY = colors.HexColor("#646B76"); LIGHT = colors.HexColor("#FDF3E4")
LOGO_PNG = os.path.join(TMP, "nine_hands_logo_blanc.png")
subprocess.run(["rsvg-convert", "-w", "1200", os.path.join(ROOT, "logo", "NineHandsLogoWhite.svg"), "-o", LOGO_PNG], check=True)

def shot(name): return Image.open(os.path.join(SHOTS, name)).convert("RGB")
src = shot("509_60_x2.png")
k = src.width / 1244.0                                 # repère de l'interface : 1244 x 862 unités (taille 60 %)

# ---------- capture annotée ----------
marks = [(1, 150, 66), (2, 622, 70), (3, 978, 70), (4, 1068, 70), (5, 1141, 70), (6, 1200, 70),
         (7, 124, 108), (8, 352, 108), (9, 235, 175), (10, 120, 336), (11, 255, 470), (12, 230, 640),
         (13, 92, 400), (14, 96, 758), (15, 1152, 400)]
ann = src.copy(); dr = ImageDraw.Draw(ann)
fnt = ImageFont.truetype(os.path.join(FN, "Poppins-Bold.ttf"), 30)
for n, x, y in marks:
    cx, cy, r = x * k, y * k, 23
    dr.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(255, 255, 255), outline=(217, 137, 31), width=5)
    dr.text((cx, cy + 1), str(n), font=fnt, fill=(120, 70, 10), anchor="mm")
annotated = os.path.join(TMP, "annotated.png"); ann.save(annotated)

def crop_u(im, box, kk=k): return im.crop(tuple(int(v * kk) for v in box))
def mod_crop(i, im=src, kk=k): return crop_u(im, (110 + 258 * i - 4, 78, 110 + 258 * i + 254, 842), kk)
crops = []
for i, name in enumerate(["premix", "compmix", "qmix", "lmix"]):
    p = os.path.join(TMP, f"mod_{name}.png"); mod_crop(i).save(p); crops.append(p)
off = shot("509_compmix_off.png"); offp = os.path.join(TMP, "off.png"); mod_crop(1, off, off.width / 1244.0).save(offp)
meters = os.path.join(TMP, "meters.png"); crop_u(src, (14, 96, 106, 690)).save(meters)
top = os.path.join(TMP, "top.png"); crop_u(src, (420, 14, 1240, 70)).save(top)

# ---------- couverture : fenêtre détourée (coins arrondis) sur fond noir, reflet au sol, halo ambre très doux ----------
cut_src = shot("509_60_x2.png")
cutw, cuth = cut_src.size
rmask = Image.new("L", cut_src.size, 0); ImageDraw.Draw(rmask).rounded_rectangle((0, 0, cutw - 1, cuth - 1), radius=int(14 * k), fill=255)
cut = Image.new("RGBA", cut_src.size, (0, 0, 0, 0)); cut.paste(cut_src, (0, 0), rmask)
cw, ch = cut.size
pad = int(cw * 0.10)
canvas = Image.new("RGBA", (cw + 2 * pad, int(ch * 1.30) + pad), (0, 0, 0, 255))
yy, xx = np.mgrid[0:canvas.height, 0:canvas.width].astype(np.float64)
gcx, gcy = canvas.width / 2, pad + ch * 0.45
glow = np.exp(-(((xx - gcx) / (cw * 0.52)) ** 2 + ((yy - gcy) / (ch * 0.48)) ** 2)) * 34
edge = np.clip(np.minimum.reduce([xx, canvas.width - 1 - xx, yy, canvas.height - 1 - yy]) / (pad * 0.9), 0, 1)
glow *= edge ** 2
halo = np.dstack([glow * 1.0, glow * 0.70, glow * 0.29, np.full_like(glow, 255)]).astype(np.uint8)
canvas = Image.alpha_composite(canvas, Image.fromarray(halo, "RGBA"))
refl = cut.transpose(Image.FLIP_TOP_BOTTOM)
ra = np.array(refl).astype(np.float64)
fade = np.clip(1 - np.arange(refl.height) / (refl.height * 0.22), 0, 1) ** 1.6 * 0.22
ra[..., 3] *= fade[:, None]
canvas.alpha_composite(Image.fromarray(ra.astype(np.uint8), "RGBA"), (pad, pad + ch + 6))
canvas.alpha_composite(cut, (pad, pad))
canvas = canvas.crop((0, 0, canvas.width, pad + int(ch * 1.20)))
cover = os.path.join(TMP, "cover_cutout.png"); canvas.convert("RGB").save(cover)
COVER_PAD, COVER_CW, COVER_CH = pad, cw, ch

def img(path, width):
    im = Image.open(path); h = width * im.height / im.width
    return RLImage(path, width=width, height=h)

# ---------- styles ----------
st = {
    "h1": ParagraphStyle("h1", fontName="PopB", fontSize=20, leading=24, textColor=ACC, spaceAfter=8, spaceBefore=4, keepWithNext=1),
    "h2": ParagraphStyle("h2", fontName="PopM", fontSize=13, leading=17, textColor=DARK, spaceAfter=4, spaceBefore=10, keepWithNext=1),
    "p": ParagraphStyle("p", fontName="Pop", fontSize=9.6, leading=14, textColor=DARK, spaceAfter=5),
    "small": ParagraphStyle("small", fontName="Pop", fontSize=8.2, leading=11.5, textColor=GREY, spaceAfter=6),
    "cell": ParagraphStyle("cell", fontName="Pop", fontSize=8.4, leading=11, textColor=DARK),
    "cellb": ParagraphStyle("cellb", fontName="PopM", fontSize=8.4, leading=11, textColor=DARK),
}
def P(t, s="p"): return Paragraph(t, st[s])
def bullets(items): return [P("&bull;&nbsp;&nbsp;" + i) for i in items]
def table(rows, widths, header=True):
    data = [[P(c, "cellb" if (header and r == 0) else "cell") for c in row] for r, row in enumerate(rows)]
    t = Table(data, colWidths=widths, repeatRows=1 if header else 0)
    style = [("VALIGN", (0, 0), (-1, -1), "TOP"), ("LINEBELOW", (0, 0), (-1, -1), 0.3, colors.HexColor("#EADFCF")),
             ("TOPPADDING", (0, 0), (-1, -1), 3), ("BOTTOMPADDING", (0, 0), (-1, -1), 3)]
    if header: style += [("BACKGROUND", (0, 0), (-1, 0), LIGHT), ("LINEBELOW", (0, 0), (-1, 0), 0.8, ACC)]
    t.setStyle(TableStyle(style)); return t
def side(image, width, flow):
    t = Table([[flow, [img(image, width)]]], colWidths=[W - width - 6 * mm, width + 6 * mm])
    t.setStyle(TableStyle([("VALIGN", (0, 0), (-1, -1), "TOP"), ("LEFTPADDING", (0, 0), (0, 0), 0), ("RIGHTPADDING", (-1, 0), (-1, 0), 0)]))
    return t

W = A4[0] - 36 * mm
f = [NextPageTemplate("p"), Spacer(1, 1), PageBreak()]

# ---------- 1. Présentation ----------
f.append(P("1. Présentation", "h1"))
f.append(P("<b>509</b> est une tranche de console au format <b>série 500</b> : quatre modules montés côte à côte dans un même châssis, comme les modules d'un « lunchbox » de studio. Chaque module est un plugin NINE HANDS | DSP complet, avec son moteur d'origine :"))
f += bullets(["<b>PreMix</b> : préampli de console (Tube, Transistor, Op-Amp, Neve VR Legend, SSL 4000 G, Digital).",
              "<b>CompMix</b> : compresseur optique façon LA-2A, avec son mode multibande.",
              "<b>QMix</b> : égaliseur paramétrique à quatre bandes, avec égalisation dynamique et caractère SSL ou Neve.",
              "<b>LMix</b> : limiteur true peak."])
f.append(P("Les moteurs sont exactement ceux des plugins PreMix, CompMix, QMix et LMix : même son, mêmes réglages. 509 les réunit dans une interface unique, ajoute un TRIM d'entrée et de sortie avec leurs vumètres, et laisse choisir l'ordre de la chaîne."))

# ---------- 2. Installation ----------
f.append(P("2. Installation", "h1"))
f.append(P("Windows", "h2"))
f.append(P("Téléchargez <b>509-VST3-Windows.zip</b>, décompressez-le et copiez le dossier <b>509.vst3</b> dans <b>C:\\Program Files\\Common Files\\VST3</b>."))
f.append(P("macOS", "h2"))
f.append(P("Téléchargez <b>509-VST3-macOS.zip</b>, décompressez-le et copiez <b>509.vst3</b> dans <b>~/Library/Audio/Plug-Ins/VST3</b> (binaire universel Apple Silicon et Intel). Le plugin est signé ad hoc : au premier lancement, autorisez-le si besoin dans Réglages Système &gt; Confidentialité et sécurité."))
f.append(P("Dans Reaper", "h2"))
f.append(P("Options &gt; Preferences &gt; Plug-ins &gt; VST : <b>Re-scan</b>. 509 apparaît sous le nom <b>509 (NINE HANDS | DSP)</b>. Il accepte une piste mono ou stéréo et annonce sa latence au DAW, qui la compense."))
f.append(PageBreak())

# ---------- 3. Vue d'ensemble ----------
f.append(P("3. Vue d'ensemble", "h1"))
f.append(img(annotated, W)); f.append(Spacer(1, 3 * mm))
ov = [["N°", "Élément", "Rôle"],
      ["1", "509", "Logo et nom du plugin."],
      ["2", "Barre de presets", "Flèches : preset précédent / suivant ; clic sur le nom : liste des presets. Devient la ligne d'état pendant un réglage (section 12)."],
      ["3", "Annuler / Rétablir", "Revient sur les derniers réglages (64 pas)."],
      ["4", "A / B", "Deux réglages complets à comparer ; « Copy A to B » dans le menu."],
      ["5", "OS", "Suréchantillonnage de la tranche : 1× (sans latence ajoutée) ou 4× (meilleure qualité)."],
      ["6", "Réglages", "Menu principal : presets, MIDI, taille de la fenêtre, Glow."],
      ["7", "Poignée", "Glisser le module pour changer l'ordre de la chaîne. Clic droit : menu du module."],
      ["8", "Marche / arrêt", "Allume ou contourne le module (section 4)."],
      ["9", "Écran", "Console et saturation (PreMix), VU (CompMix), courbe (QMix), historique (LMix)."],
      ["10", "Sélecteurs", "Modes du module, en accès direct."],
      ["11", "Potard principal", "Le réglage le plus utilisé du module."],
      ["12", "Potards secondaires", "Quatre réglages par module, valeur affichée dessous."],
      ["13", "IN", "Vumètre d'entrée (après le TRIM d'entrée), voyants d'écrêtage, crête maximale."],
      ["14", "TRIM", "Gain d'entrée (à gauche) et de sortie (à droite), −18 à +18 dB."],
      ["15", "OUT", "Vumètre de sortie, plafond de LMix (trait rouge), sonie court terme."]]
f.append(table(ov, [9 * mm, 34 * mm, W - 43 * mm]))
f.append(PageBreak())

# ---------- 4. La chaîne ----------
f.append(P("4. La chaîne", "h1"))
f.append(P("Le signal entre par le TRIM d'entrée, traverse les quatre modules de <b>gauche à droite</b>, puis sort par le TRIM de sortie. L'ordre par défaut est PreMix, CompMix, QMix, LMix."))
f += bullets(["<b>Changer l'ordre</b> : saisissez un module par sa poignée (les six points à gauche de son nom) et faites-le glisser ; un trait de couleur montre où il va s'insérer. Clic droit sur la poignée : <b>Move left</b> / <b>Move right</b>. Menu principal : <b>Reset chain order</b>.",
              "Exemple : mettre QMix avant CompMix pour égaliser avant la compression ; garder LMix en dernier pour que son plafond soit celui de la sortie.",
              "<b>Marche / arrêt</b> : le bouton en haut à droite de chaque module le contourne, en fondu et sans décalage de temps. Un module éteint passe en gris : couleur d'accent, anneaux des potards, voyants et halos s'éteignent, l'écran s'assombrit, le VU de CompMix s'éteint et son aiguille retombe. Les réglages restent visibles.",
              "<b>Veille</b> : 250 ms après son arrêt, un module n'est plus calculé du tout ; 509 le remplace par un retard exact de sa latence (le son reste aligné). Au rallumage, le module est d'abord « réchauffé » sur l'audio des dernières dizaines de millisecondes, puis repris en fondu : aucun clic. Le MIDI appris (un footswitch qui le rallume) lui parvient pendant la veille.",
              "<b>Sans clic</b> : changer l'ordre, charger un preset, passer de A à B, annuler ou changer le suréchantillonnage se fait pendant un très court silence (fondu de 5 ms, le temps que l'audio en route dans les modules sorte, puis remontée)."])
f.append(side(offp, 40 * mm, [P("Module éteint (CompMix) : les réglages restent lisibles et reviennent tels quels quand on le rallume.", "small"),
                               P("La latence totale (somme des modules) est annoncée au DAW. Elle dépend surtout du suréchantillonnage (bouton OS) : environ 13,7 ms à 48 kHz en 4×.", "small")]))

# ---------- 5. PreMix ----------
f.append(PageBreak())
f.append(P("5. PreMix : préampli de console", "h1"))
f.append(side(crops[0], 46 * mm, [
    P("<b>Consoles</b> : six boutons en accès direct (TUBE, TRANS, OP-AMP / NEVE, SSL, DIGI). Un clic sur l'écran passe à la console suivante (moitié gauche : précédente). Chaque console a sa saturation, ses harmoniques et sa courbe de grave et d'aigu."),
    P("<b>Écran</b> : nom de la console, rang (4 / 6), les six voyants, et une barre de saturation qui grandit avec la charge du préampli. La valeur affichée est le DRIVE."),
    table([["Réglage", "Plage", "Rôle"],
           ["DRIVE", "−24 à +24 dB", "Gain d'entrée du préampli : plus haut, plus de saturation."],
           ["LOW / HIGH", "−12 à +12 dB", "Correcteurs de grave et d'aigu de la console."],
           ["HPF", "20 à 400 Hz", "Filtre passe-haut."],
           ["OUTPUT", "−24 à +24 dB", "Niveau de sortie du module."]], [20 * mm, 22 * mm, W - 46 * mm - 6 * mm - 42 * mm]),
    P("Clic droit sur la poignée : <b>Bus mode</b> (mode bus de la console), <b>Transformer</b> (transformateur de sortie, allumé par défaut), <b>Auto gain</b> (compense le DRIVE).", "small")]))

# ---------- 6. CompMix ----------
f.append(P("6. CompMix : compresseur optique", "h1"))
f.append(side(crops[1], 46 * mm, [
    P("<b>VU</b> : le VU-mètre d'Anode (cadran éclairé, aiguille et mécanique) affiche la <b>réduction de gain</b> : au repos, l'aiguille est sur 0 ; elle part vers la gauche quand CompMix compresse (−3 = 3 dB de réduction), avec la balistique d'un vrai galvanomètre."),
    P("<b>COMP / LIMIT</b> : taux doux ou limiteur, comme sur un LA-2A. <b>1 BANDE / MULTIBANDE</b> : compression sur tout le signal, ou sur quatre bandes."),
    table([["Réglage", "Plage", "Rôle"],
           ["PEAK REDUCTION", "0 à 100", "Quantité de compression."],
           ["GAIN", "0 à 100", "Gain de sortie (rattrapage)."],
           ["MIX", "0 à 100 %", "Compression parallèle (100 % = tout compressé)."],
           ["SC HPF", "20 à 500 Hz", "Filtre du sidechain : le grave fait moins compresser."],
           ["OUTPUT", "−12 à +12 dB", "Niveau de sortie du module."]], [26 * mm, 18 * mm, W - 46 * mm - 6 * mm - 44 * mm])]))

# ---------- 7. QMix ----------
f.append(PageBreak())
f.append(P("7. QMix : égaliseur", "h1"))
f.append(side(crops[2], 46 * mm, [
    P("Quatre bandes : <b>LOW</b> (plateau grave), <b>L-MID</b> et <b>H-MID</b> (cloches), <b>HIGH</b> (plateau aigu), avec les couleurs de QMix : rouge, turquoise, rose, vert."),
    P("<b>Choisir une bande</b> : bouton LOW / L-MID / H-MID / HIGH, ou clic sur son point dans l'écran. Les potards GAIN, FREQ, Q et DYN, le sélecteur et l'anneau prennent alors la couleur de la bande."),
    P("<b>Sur l'écran</b> : glisser un point règle sa fréquence (horizontalement) et son gain (verticalement). On voit la contribution de chaque bande (zones teintées), la courbe totale (blanche) et une bulle avec la fréquence et le gain de la bande choisie."),
    P("<b>CLEAN / SSL / NEVE</b> : caractère analogique de QMix (réponse et couleur de la console choisie)."),
    table([["Réglage", "Plage", "Rôle"],
           ["GAIN", "−30 à +30 dB", "Gain de la bande choisie."],
           ["FREQ", "10 Hz à 30 kHz", "Fréquence de la bande."],
           ["Q", "0,025 à 40", "Largeur (cloche) ou pente (plateau)."],
           ["DYN", "−30 à +30 dB", "Égalisation dynamique : à 0, coupée (OFF) ; sinon, la bande ajoute ou retire jusqu'à cette valeur selon le niveau."],
           ["OUTPUT", "−36 à +36 dB", "Niveau de sortie du module."]], [16 * mm, 24 * mm, W - 46 * mm - 6 * mm - 40 * mm])]))

# ---------- 8. LMix ----------
f.append(P("8. LMix : limiteur true peak", "h1"))
f.append(side(crops[3], 46 * mm, [
    P("<b>Écran</b> : historique défilant de l'entrée (gris), de la sortie (blanc) et de la réduction de gain (rouge, depuis le haut), plafond en pointillés et maximum de réduction (un clic sur l'écran le remet à zéro)."),
    P("<b>Styles</b> : CLEAN (Transparent), PUNCH, LOUD, MODERN en accès direct ; les huit styles de LMix (Dynamic, Bus, Safe, Aggressive…) sont dans le menu du module (clic droit sur la poignée)."),
    P("<b>TRUE PEAK</b> : plafond en dBTP (crêtes entre échantillons comprises). <b>AUTO REL.</b> : relâchement adaptatif."),
    table([["Réglage", "Plage", "Rôle"],
           ["GAIN", "−12 à +30 dB", "Pousse le signal dans le limiteur : plus de niveau."],
           ["CEILING", "−30 à 0 dB", "Plafond de sortie."],
           ["RELEASE", "1 à 1 000 ms", "Relâchement (« A » : relâchement adaptatif actif)."],
           ["LOOKAHEAD", "0 à 5 ms", "Avance : descente du gain avant la crête."],
           ["LINK", "0 à 100 %", "Liaison stéréo des transitoires."]], [20 * mm, 22 * mm, W - 46 * mm - 6 * mm - 42 * mm]),
    P("Menu du module : <b>Unity gain</b> (comparer à volume égal), <b>DC offset filter</b>.", "small")]))

# ---------- 9. TRIM et vumètres ----------
f.append(CondPageBreak(90 * mm))
f.append(P("9. TRIM et vumètres", "h1"))
f.append(side(meters, 20 * mm, [
    P("<b>TRIM</b> d'entrée (à gauche) et de sortie (à droite) : −18 à +18 dB, lissés. Le TRIM d'entrée règle le niveau qui attaque toute la chaîne (et donc la saturation de PreMix et la compression de CompMix) ; le TRIM de sortie règle le niveau final, après LMix."),
    P("<b>IN / OUT</b> : crêtes de 0 à −60 dB, mêmes couleurs que les vumètres de LMix (vert, ambre, rouge près de 0), trait blanc de maintien de crête. Sur OUT, le trait rouge marque le plafond de LMix."),
    P("<b>Voyants d'écrêtage</b> au-dessus des barres : ils s'allument au-delà de 0 dBFS et restent allumés ; un clic sur le vumètre les éteint et remet les maxima à zéro."),
    P("<b>Valeurs</b> : IN affiche la crête maximale (PEAK) ; OUT affiche la sonie court terme de la sortie (LUFS-S, sur 3 s, selon EBU R128).")]))

# ---------- 10. Presets ----------
f.append(CondPageBreak(95 * mm))
f.append(P("10. Presets", "h1"))
f.append(P("Flèches de la barre de presets, clic sur son nom, menu principal &gt; Presets, ou menu de presets du DAW. Les presets d'usine sont rangés par catégorie (Voix, Batterie, Basse, Guitare, Claviers, Bus, Master, Créatif). Un astérisque après le nom signale un preset modifié. <b>Save preset...</b> et <b>Load preset...</b> enregistrent et rechargent toute la tranche (fichiers .n509, dossier Documents/NINE HANDS DSP/509 Presets). Les réglages non cités gardent leur valeur par défaut ; le suréchantillonnage n'est pas changé."))
f.append(table([["Preset", "Contenu"],
                ['Default', "Tous les modules à leurs réglages d'origine, QMix à plat (Clean)."],
                ['Voix · Pop', 'PreMix Op-Amp, HPF 90 Hz ; CompMix PEAK 55 ; QMix creux à 320 Hz, présence 4,2 kHz, air ; LMix Transparent.'],
                ['Voix · Rock', 'PreMix Neve VR, DRIVE +5 dB ; CompMix PEAK 65, sidechain HF ; QMix creux à 400 Hz, présence 2,8 kHz +3 dB ; LMix Punch.'],
                ['Voix · Rap', 'PreMix SSL ; CompMix PEAK 55 ; QMix creux à 300 Hz, présence 5 kHz, air 12 kHz ; LMix Punch, un peu de transitoire.'],
                ['Voix · Choeurs', 'PreMix Tube, HPF 150 Hz ; grave allégé, présence en retrait, air +3 dB ; LMix éteint.'],
                ['Voix · Podcast', 'PreMix Digital ; CompMix PEAK 60 ; QMix clarté de la parole ; LMix Safe, GAIN +6 dB, CEILING −1 dB.'],
                ['Batterie · Kick', 'PreMix SSL, LOW +2 ; CompMix en Limit ; QMix 60 Hz +3, creux à 350 Hz, clic à 4 kHz ; LMix Punch, transitoire.'],
                ['Batterie · Caisse claire', 'PreMix Neve VR, DRIVE +6 dB ; CompMix MIX 70 % ; QMix corps à 200 Hz, creux à 500 Hz, claquant à 5 kHz.'],
                ['Batterie · Overheads', 'PreMix Transistor, HPF 120 Hz ; compression légère ; grave et bas-médium allégés, air +2,5 dB ; LMix éteint.'],
                ['Batterie · Bus punchy', 'PreMix SSL en mode bus ; CompMix PEAK 60, MIX 60 % ; QMix creux à 380 Hz, claquant à 5 kHz ; LMix Punch.'],
                ['Batterie · Parallèle écrasée', 'PreMix Tube très poussé ; CompMix en Limit écrasé, MIX 40 % ; LMix Aggressive avec clip.'],
                ['Basse · Ronde', 'PreMix Tube, DRIVE +7 dB ; QMix grave 80 Hz, creux à 400 Hz, attaque 1,8 kHz ; LMix Bus.'],
                ['Basse · Metal (accordage grave)', 'PreMix SSL ; CompMix PEAK 55 ; QMix 70 Hz +2, creux à 250 Hz, grain à 1,2 kHz +3 dB, aigu −3 dB ; LMix Bus.'],
                ['Guitare · Électrique rythmique', 'PreMix Neve VR ; coupe-bas 80 Hz et coupe-haut 11 kHz, creux à 300 Hz ; LMix éteint.'],
                ['Guitare · Metal 7 cordes', 'PreMix SSL ; coupe-bas 70 Hz, creux à 350 Hz, mordant à 2,2 kHz, coupe-haut 9,5 kHz ; LMix éteint.'],
                ['Guitare · Lead', 'PreMix Tube ; coupe-bas 100 Hz, médium à 1,8 kHz +2,5 dB ; LMix éteint.'],
                ['Guitare · Acoustique', 'PreMix Transistor ; creux à 220 Hz, brillance 12 kHz ; LMix Transparent.'],
                ['Claviers · Piano', 'PreMix Neve VR ; compression douce ; bas-médium allégé, légère brillance.'],
                ['Claviers · Synthés et nappes', 'PreMix Tube ; CompMix MIX 70 % ; grave allégé, air à 10 kHz ; LMix éteint.'],
                ['Bus · Instruments', 'PreMix Neve VR en mode bus ; compression de colle légère ; LMix Bus.'],
                ['Master · Rock moderne', 'PreMix Neve VR, DRIVE +6 dB ; CompMix PEAK 42 ; QMix SSL, H-MID +2,5 dB ; LMix Punch, GAIN +5,5 dB, CEILING −0,3 dB.'],
                ['Master · Doux', 'PreMix Neve VR en mode bus, DRIVE +2 dB ; CompMix PEAK 30 ; QMix légères pentes ; LMix Modern, CEILING −1 dB.'],
                ['Master · Streaming -14 LUFS', 'PreMix Digital ; compression légère ; LMix Transparent, CEILING −1 dB, lookahead 3 ms (ajuster GAIN pour viser −14 LUFS).'],
                ['Master · Club fort', 'PreMix SSL ; QMix 55 Hz +1,5 ; LMix Loud, GAIN +9 dB, CEILING −0,3 dB, clip 30 %.'],
                ['Master · Transparent', 'PreMix et CompMix éteints, QMix à plat ; LMix Transparent seul.'],
                ['Créatif · Lo-fi chaleureux', 'PreMix Tube saturé, HIGH −6 ; CompMix PEAK 70 ; coupe-bas 120 Hz, bosse à 900 Hz, coupe-haut 5,5 kHz.'],
                ['Créatif · Radio / téléphone', 'PreMix Op-Amp saturé ; bande étroite 400 Hz – 3,5 kHz, bosse à 1,8 kHz ; LMix Aggressive.']],
               [52 * mm, W - 52 * mm]))

# ---------- 11. MIDI ----------
f.append(P("11. MIDI et automation", "h1"))
f += bullets(["Tous les réglages des quatre modules sont automatisables dans le DAW (noms préfixés : « PreMix Input », « CompMix Peak Reduction », « QMix Band 3 Gain », « LMix Ceiling »…), ainsi que Trim In et Trim Out.",
              "<b>MIDI Learn</b> : clic droit sur un potard, un sélecteur ou un bouton marche &gt; <b>MIDI Learn</b>, puis bougez la pédale d'expression ou le bouton MIDI. La ligne d'état affiche MIDI LEARN puis le CC appris. <b>Clear MIDI</b> retire l'assignation.",
              "Aucun CC n'est assigné par défaut. Les assignations sont sauvegardées avec le projet."])

# ---------- 12. Fenêtre ----------
f.append(P("12. Fenêtre et ligne d'état", "h1"))
f.append(img(top, W))
f.append(P("La fenêtre s'ouvre à la taille par défaut (<b>60 %</b>) et ne peut pas être réduite en dessous. Menu principal &gt; <b>Plugin size</b> : 60 %, 75 % ou 100 % (enregistrée avec le projet) ; le coin en bas à droite agrandit jusqu'à 100 % en gardant les proportions. <b>Glow intensity</b> : 25, 50, 75 ou 100 % pour l'intensité des halos (anneaux, voyants, sélecteurs)."))
f.append(P("La <b>barre de presets</b> et la <b>ligne d'état</b> partagent la même pastille : dès qu'un réglage bouge (souris, molette, automation, MIDI), la ligne d'état affiche son nom et sa valeur, puis s'efface 2,5 s après le dernier mouvement."))
f.append(P("Potards : glisser verticalement (Maj : réglage fin), molette, <b>double-clic</b> : valeur par défaut, <b>clic droit</b> : MIDI Learn. Clic droit sur le fond de la fenêtre : menu principal.", "small"))

# ---------- 13. Conseils ----------
f.append(CondPageBreak(150 * mm))
f.append(P("13. Conseils d'utilisation", "h1"))
f += bullets(["Réglez d'abord le <b>TRIM d'entrée</b> pour que IN culmine vers −12 à −6 dB : PreMix et CompMix sont réglés pour ce niveau.",
              "Sur un bus ou un master, partez de <b>Master · Rock moderne</b> ou <b>Master · Doux</b> (ou <b>Bus · Instruments</b> sur un bus), puis ajustez le DRIVE de PreMix à l'oreille et le GAIN de LMix jusqu'à la sonie voulue.",
              "Pour juger un module, éteignez-le et rallumez-le : il est contourné sans décalage de temps.",
              "Laissez LMix en dernier pour que le plafond soit garanti en sortie ; le TRIM de sortie peut alors seulement baisser le niveau.",
              "Pour l'export final, gardez OS en 4×."])

# ---------- 14. Caractéristiques ----------
f.append(KeepTogether([P("14. Caractéristiques techniques", "h1"), table([
    ["Format", "VST3 (Windows 64 bits, macOS universel), mono ou stéréo"],
    ["Modules", "PreMix, CompMix, QMix (4 bandes), LMix : moteurs d'origine de ces plugins, ordre libre"],
    ["TRIM", "entrée et sortie, −18 à +18 dB, lissés (20 ms)"],
    ["Mesures", "crêtes d'entrée et de sortie (0 à −60 dB, maintien), voyants d'écrêtage, sonie court terme de la sortie (EBU R128)"],
    ["Suréchantillonnage", "1× ou 4× (PreMix, CompMix, LMix) ; latence annoncée au DAW et vérifiée à l'échantillon près : 407 échantillons en 1× et 657 en 4× à 48 kHz (environ 8,5 et 13,7 ms)"],
    ["Qualité mesurée", "repliement à −100 dB et plus bas en 4× (sinus de 7,9 kHz) ; QMix et LMix neutres sans distorsion mesurable (−93 dB) ; harmoniques voulues de PreMix (−45 dB à 1 kHz, −12 dBFS, console Neve VR) et de CompMix (−51 dB) ; aucun bruit ajouté"],
    ["Charge processeur", "tranche complète 6 % d'un cœur en 1×, 13 % en 4× ; tout contourné : 1,3 % (modules en veille) (48 kHz, mesure indicative)"],
    ["Presets", "27 presets de tranche en 8 catégories, sauvegarde .n509, A / B, annuler / rétablir (64 pas)"],
    ["MIDI", "MIDI Learn sur tous les réglages, aucun CC par défaut ; tous les réglages automatisables"],
    ["Fenêtre", "60 / 75 / 100 %, jamais sous 60 %"]],
    [30 * mm, W - 30 * mm], header=False)]))

def deco(c, doc):
    c.saveState()
    c.setFillColor(DARK); c.rect(0, A4[1] - 6 * mm, A4[0], 6 * mm, stroke=0, fill=1)
    c.setFillColor(ACC); c.rect(0, A4[1] - 6.8 * mm, A4[0], 0.8 * mm, stroke=0, fill=1)
    c.setFont("Pop", 7.5); c.setFillColor(GREY)
    c.drawString(18 * mm, 10 * mm, "509 (NINE HANDS | DSP) · v" + VERSION)
    c.drawRightString(A4[0] - 18 * mm, 10 * mm, str(doc.page))
    c.restoreState()

# ---- Couverture « minimale » (modèle 6) : gabarit fixe commun à toutes les notices ----
COVER_NAME = "509"; COVER_SUB = "Tranche de console série 500"
PEDAL_H, PEDAL_MAXW, PEDAL_TOP = 82 * mm, 115 * mm, 84 * mm
LANG_TOP = 18 * mm
NAME_TOP, NAME_PT = 194 * mm, 30
SUB_TOP, SUB_PT = 208 * mm, 10
LOGO_W, LOGO_BOTTOM = 38 * mm, 22 * mm
BAND_H = 3 * mm
def cover_bg(c, doc):
    c.saveState(); c.setFillColor(colors.black); c.rect(0, 0, A4[0], A4[1], stroke=0, fill=1)
    c.setFillColor(ACC); c.rect(0, 0, A4[0], BAND_H, stroke=0, fill=1)
    def line(text, top, font, size, cs, col):
        w = pdfmetrics.stringWidth(text, font, size) + cs * (len(text) - 1)
        t = c.beginText((A4[0] - w) / 2, A4[1] - top - size * 0.8); t.setFont(font, size); t.setCharSpace(cs)
        t.setFillColor(col); t.textOut(text); c.drawText(t)
    line("FRANÇAIS", LANG_TOP, "PopM", 8.5, 0, ACC_L)
    ci = Image.open(cover); iw, ih = ci.size
    kk = min(PEDAL_H / COVER_CH, PEDAL_MAXW / COVER_CW)
    dw, dh = iw * kk, ih * kk
    y0 = A4[1] - (PEDAL_TOP + (PEDAL_H - COVER_CH * kk) / 2) + COVER_PAD * kk
    c.drawImage(cover, (A4[0] - dw) / 2, y0 - dh, dw, dh)
    line(COVER_NAME, NAME_TOP - NAME_PT * 0.02, "Title", NAME_PT, NAME_PT * 0.5, colors.white)
    line(COVER_SUB, SUB_TOP, "Pop", SUB_PT, 1.5, colors.HexColor("#BDC4B8"))
    lw, lh = Image.open(LOGO_PNG).size
    c.drawImage(LOGO_PNG, (A4[0] - LOGO_W) / 2, LOGO_BOTTOM, LOGO_W, LOGO_W * lh / lw, mask="auto")
    c.restoreState()

doc = BaseDocTemplate(OUT, pagesize=A4, leftMargin=18 * mm, rightMargin=18 * mm, topMargin=16 * mm, bottomMargin=18 * mm,
                      title="509 - Notice v" + VERSION, author="NINE HANDS | DSP")
doc.addPageTemplates([PageTemplate(id="cover", frames=[Frame(doc.leftMargin, doc.bottomMargin, doc.width, doc.height, id="fc")], onPage=cover_bg),
                      PageTemplate(id="p", frames=[Frame(doc.leftMargin, doc.bottomMargin, doc.width, doc.height, id="f")], onPage=deco)])
doc.build(f)
print(OUT)
