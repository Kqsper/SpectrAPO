# SpectrAPO – traitement du micro en temps réel (comme Equalizer APO)

## Comment ça marche
Equalizer APO n'est pas un « micro virtuel » : c'est un **APO** (Audio Processing Object), un composant COM
que le moteur audio de Windows (`audiodg.exe`) charge dans la chaîne du micro. Le son est donc modifié
**avant** d'arriver à Discord, OBS, etc. — il n'y a rien à choisir dans ces logiciels.

```
Micro ─► moteur audio Windows ─► [ SpectrAPO_APO.dll ─► gain.dll ─► noisesuppression.dll ─► noisegate.dll ─► equalizer.dll ─► compressor.dll ─► deesser.dll ─► pitch.dll ─► delay.dll ─► reverb.dll ─► autres .dll ] ─► Discord / OBS / ...
                                          ▲
        SpectrAPO.exe ── mémoire partagée (C:\ProgramData\SpectrAPO\shared.bin) ── curseur temps réel
```

* `SpectrAPO_APO.dll` : l'APO. Charge les plugins listés dans la mémoire partagée et leur passe le son (float32).
* `gain.dll` : plugin de gain intégré (−20 à +20 dB, lissé pour éviter les clics) (les blocs empilés bleu → rouge sont dans l'application).
* `reverb.dll` : réverbération intégrée (type Freeverb : 8 filtres en peigne + 4 passe-tout). Réglages : **Mix**, **Taille**, **Amortissement**, **Pré-délai** (0-100 ms). Désactivée à la première installation : clique sur le bouton rond « Reverb » pour régler (la croix ou Échap annule, **Enregistrer** garde), puis sur **Actif / Inactif**.
* `delay.dll` : écho intégré (ligne à retard avec répétitions et filtre passe-bas dans la boucle). Réglages : **Mix** (niveau des échos), **Temps** (20-1000 ms), **Répétitions** (0-90 %), **Amortissement** (échos de plus en plus sourds). Placé juste avant la reverb dans la chaîne, désactivé à la première installation : clique sur le bouton rond « Delay » (trois cercles) pour régler (la croix ou Échap annule, **Enregistrer** garde), puis sur **Actif / Inactif**.
* `megaphone.dll` : **Mégaphone** intégré (voix de porte-voix : bande étroite, nasillarde, saturée). Chaîne : passe-haut (4e ordre) → bosse nasillarde au milieu de la bande → saturation → passe-bas (4e ordre), sans latence. Réglages : **Mix** (0-100 %, 100 par défaut), **Distorsion** (0-100 %, 80 par défaut), **Coupe-graves** (200-1200 Hz, 500 par défaut) et **Coupe-aigus** (1500-6000 Hz, 3500 par défaut). Désactivé à la première installation, ajouté à la fin de la chaîne (carte « Effets » : bouton rond en forme de mégaphone, **Actif / Inactif**, **Ordre N** et un bouton **Raccourci** pour l'activer / le couper au clavier).
* `vibrato.dll` : **Vibrato** intégré (la hauteur de la voix monte et descend en cadence). La voix est relue dans une ligne à retard dont la longueur oscille (oscillateur sinusoïdal lent, interpolation cubique) : la hauteur varie, et comme pour le Pitch les formants (le timbre) suivent. Réglages : **Vitesse** (0,5-15 Hz, 3,5 par défaut) et **Puissance du formant** (0-100 %, 100 par défaut; 100 % = la hauteur et le timbre oscillent de ±300 centièmes de ton, 0 % = voix inchangée). Désactivé à la première installation, ajouté à la fin de la chaîne (carte « Effets » : bouton rond avec deux ondes qui se croisent, **Actif / Inactif**, **Ordre N** et un bouton **Raccourci** pour l'activer / le couper au clavier). Retard moyen ≈ 8 ms aux réglages par défaut (jusqu'à ≈ 55 ms à 100 % et 0,5 Hz), nul à 0 %.
* `pitch.dll` : changement de voix intégré (hauteur **et** timbre : les formants suivent la hauteur, comme une voix de géant ou de souris). Deux réglages :
  **Voix grave** (de *très grave*, −12 demi-tons, à *normale*) et **Voix aiguë** (de *normale* à *très aiguë*, +12 demi-tons). Un seul des deux est appliqué à la fois
  (celui dont la pastille est verte dans la fenêtre : glisser un curseur l'active). Placé avant le delay et la reverb, désactivé à la première installation ;
  clique sur le bouton rond « Pitch » (onde qui monte en fréquence) pour régler (la croix ou Échap annule, **Enregistrer** garde). Latence ≈ 20 ms.
* `deesser.dll` : De-esser **split-band** (réduit les « sssss » trop forts). Un crossover Linkwitz-Riley 24 dB/oct coupe le son en deux bandes à la **Fréquence de coupure** : le corps de la voix (dessous) et les aigus (dessus, où vivent les « s »). Quand le niveau des aigus dépasse le **Seuil** (et qu'il s'agit bien d'un « s », pas d'une voyelle), seule la bande aiguë est baissée (jusqu'à **Réduction max**), puis les deux bandes sont recollées : sans réduction, le son est identique à l'original. Réglages : **Seuil** (-70 à -10 dB), **Fréquence de coupure** (4 à 10 kHz, 5 kHz par défaut), **Réduction max** (0 à 24 dB). Pas de raccourci clavier. Désactivé à la première installation, placé après l'égaliseur et avant le pitch. Réglages dans l'application (carte « De-esser »). Aucun thread, aucun fichier et aucune mesure dans `audiodg.exe` : le plugin ne fait que filtrer le son.
* `noisegate.dll` : **Noise Gate** intégré (coupe les bruits de fond quand tu ne parles pas : clavier, souffle, ventilateur). Détection crête, canaux liés, hystérésis de 4 dB (le gate se referme à « Seuil − 4 dB », pas de battement autour du seuil) et anticipation de 3 ms (le début des mots n'est pas mangé). Réglages : **Seuil** (-80 à -10 dB, -45 par défaut), **Attaque** (0,5-50 ms, 2 par défaut), **Maintien** (0-500 ms, 150 par défaut : le gate reste ouvert un moment après la voix), **Relâchement** (10-1000 ms, 500 par défaut : durée de fermeture) et **Réduction** (0-80 dB, 30 par défaut : de combien le son est baissé quand le gate est fermé). Pas de raccourci clavier. Désactivé à la première installation, placé juste avant l'égaliseur. Clique sur le bouton rond « Noise Gate » (onde de bruit sous deux lignes de seuil, onde de voix au-dessus) : la fenêtre montre la courbe entrée / sortie avec les valeurs en dB ; la croix ou Échap annule, **Enregistrer** garde.
* `compressor.dll` : **Compresseur** intégré (rend la voix plus régulière : ce qui dépasse le seuil est baissé, puis le volume perdu est rendu par le gain de sortie). Détection crête, canaux liés, coude doux de 6 dB. Réglages : **Seuil** (-60 à 0 dB, **-22** par défaut), **Ratio** (1:1 à 20:1, **3,0:1** par défaut), **Attaque** (1-100 ms, **5** par défaut), **Relâchement** (20-1000 ms, **120** par défaut), **Gain de sortie** (0 à +24 dB, **+3** par défaut). Pas de raccourci clavier. Désactivé à la première installation, placé juste après l'égaliseur (avant le de-esser). Clique sur le bouton rond « Compresseur » (deux flèches qui écrasent une onde) : la fenêtre montre la courbe entrée / sortie avec les valeurs en dB sur les deux axes (ligne pointillée = sans compression, ligne orange = seuil, avec sa valeur) ; la croix ou Échap annule, **Enregistrer** garde.
* `noisesuppression.dll` : **Suppression du bruit** intégrée, basée sur **RNNoise** (réseau de neurones de Xiph.Org / Mozilla, licence BSD-3 : sources et modèle dans `third_party/rnnoise`, compilés **dans** le .dll : aucun autre fichier à fournir). Retire le souffle, le ventilateur, la rue et les bruits de fond continus en gardant la voix. **Voix préservée** : RNNoise tourne avec des réglages internes fixes (pas de curseur ; constantes `NS_*` dans `common/NoiseSupParams.h`) qui n'allègent la suppression que là où la voix masque déjà le bruit : filtre de hauteur réduit de moitié (moins de timbre « métallique »), gains moyens relevés en voix (aigus et consonnes moins étouffés), plancher de gain (environ -30 dB sans voix, -18 dB en voix : pas de « trous » spectraux ni de bruit musical) et relâchement plus lent du gain (fins de mots naturelles). Sans voix, le bruit reste réduit d'une vingtaine de dB (mesuré sur des signaux de test). `NS_VOICE_PRESERVE` à 0 rétablit exactement RNNoise d'origine (sortie identique à l'octet près). RNNoise travaille en mono, à 48 kHz, par trames de 10 ms : chaque canal du micro a son propre réseau, et un ré-échantillonneur (sinc fenêtré, phase nulle) prend en charge les micros à 8, 16, 44,1, 96 ou 192 kHz. Les **3 réglages de RNNoise** : **Sensibilité** (VAD, Désactivé par défaut puis 1-100 % : RNNoise estime à chaque trame s'il y a de la voix ; sous le seuil le son est coupé, canaux liés : utile contre le clavier et la souris), **Maintien** (0-1000 ms, **200 par défaut** : le son reste ouvert ce temps après la fin de la voix, pour ne pas couper les fins de mot) et **Anticipation vocale** (0-50 ms, **10 par défaut** : quand de la voix est détectée, les ms qui la précèdent sont aussi rouvertes, le début des mots n'est pas mangé ; cela ajoute ce retard à la latence, seulement si la sensibilité est active). Sans sensibilité, seul le réseau de neurones nettoie le son (maintien et anticipation vocale sans effet). Latence : **10 ms** à 48 kHz (une trame RNNoise), 20 ms environ si les blocs de Windows ne sont pas un multiple de 480 échantillons ou si le micro n'est pas à 48 kHz. Coût : de l'ordre de 1 à 2 % d'un cœur par canal. Pas de raccourci clavier. Désactivé à la première installation, placé **avant** le noise gate (juste après le gain) : l'égaliseur et le compresseur reçoivent une voix déjà nettoyée. Clique sur le bouton rond « Suppression du bruit » (onde parasite qui devient une onde nette) : la fenêtre a trois curseurs ; la croix ou Échap annule, **Enregistrer** garde.
* `equalizer.dll` : égaliseur intégré 20 bandes (±12 dB, filtre FIR à phase linéaire de 1024 coefficients, latence ≈ 10,7 ms à 48 kHz) + analyse de ta voix (spectre en direct et voix moyenne) pour le graphique et l'Auto-EQ.
* `SpectrAPO.exe` : interface moderne. Installe l'APO sur un micro, plugins intégrés rangés en **deux parties** (voir ci-dessous), liste des plugins .dll ajoutés à la main.
  * **Traitement de la voix** (à gauche, 2 colonnes) : Gain, Égaliseur, Compresseur, De-esser, Suppression du bruit, Noise Gate.
  * **Effets** (colonne de droite : la fenêtre s'agrandit vers la droite, le panneau de l'égaliseur s'ouvre encore plus à droite) : Pitch, Delay, Reverb, Mégaphone, Vibrato.
  Le classement est seulement visuel : l'ordre réel du son est celui des boutons **Ordre N**.
  Le bouton **Ordre N**, juste sous **Actif / Inactif** de chaque carte, propose autant de positions qu'il y a de plugins (intégrés + ajoutés à la main, jusqu'à 24) ; un plugin ajouté obtient automatiquement le numéro suivant.
  Ordre par défaut : 1 Suppression du bruit, 2 Noise Gate, 3 Égaliseur, 4 Compresseur, 5 De-esser, 6 Gain, 7 Delay, 8 Reverb, 9 Pitch, 10 Mégaphone, 11 Vibrato. Le bouton **Réinitialiser ordre** (au-dessus des cartes) le rétablit ; les plugins ajoutés à la main passent ensuite.

## Soundboard (v22)
Carte **SOUNDBOARD** tout en bas de la fenêtre, sous la liste des plugins ajoutés (10 cases, 2 colonnes).
* **Import** : clic sur une case vide → choisir un `.mp3`. Seuls les **.mp3** de **10 s maximum** sont acceptés (message d'erreur sinon), **10 sons maximum**.
  Chaque son est décodé (Media Foundation) en mono 48 kHz et copié dans `C:\ProgramData\SpectrAPO\sounds\` (réglages dans `soundboard.ini`) : il reste là même si le fichier d'origine est déplacé.
* **Dans le micro** : l'APO (`SpectrAPO_APO.dll`, dans audiodg.exe) mélange le son dans le micro **après tous les plugins** (les effets de voix ne le modifient pas), via la mémoire partagée `sounds.bin`.
  Il faut donc que l'APO soit installé sur le micro (bouton « Installer ») et **mis à jour** avec cette version (l'application le propose / le fait au démarrage), et que Discord, OBS... capturent ce micro.
* **Sur ta sortie** : le même son est joué en même temps directement sur la **sortie audio par défaut** de Windows (WASAPI partagé ; si tu changes de sortie par défaut, il suit).
* **Un curseur de volume par son** (0-100 %, double-clic = 100 %, molette = 5 %), valable pour le micro **et** la sortie. Pas de volume général.
* **Un raccourci clavier par son** (bouton « Raccourci », global : fonctionne même fenêtre fermée, dans la zone de notification). Rappuyer relance le son depuis le début. Retirer un son supprime aussi son raccourci.
* Le bouton ▶ joue le son (micro + sortie).

## Interface (v12) : cartes en verre + vue « paramètres »
* **Style** : fond dégradé violet → bleu, cartes translucides, petite barre de couleur en haut à gauche de chaque carte (colorée si le plugin est **actif**, trait blanc court s'il est **inactif**),
  nom du plugin, **valeur principale en gros** (ex. `-22 DB`, `35 % MIX`) et **logo en bas à droite, sans rond**. L'onglet orange en haut à droite est le sélecteur de langue.
* **Vue d'ensemble** : le bloc micro / installation, les 11 cartes (Traitement de la voix à gauche, Effets à droite) et la liste des plugins ajoutés à la main.
  Les boutons Actif / Inactif, Ordre N et Raccourci ne sont plus sur les cartes.
* **Cliquer sur une carte** (partout sur la carte, le logo n'est plus un bouton) ouvre ses **paramètres** : les autres plugins disparaissent et laissent la place à :
  * à gauche, un **curseur par réglage de base** dans le même style que les cartes (clic / glisser, molette = un pas, double-clic = valeur par défaut) ; pour l'**égaliseur**, c'est son panneau habituel (graphique, 20 curseurs, Auto-EQ, presets) ;
  * à droite, la carte résumé et les boutons **Activer / Désactiver**, **Ordre N**, **Raccourci** (Reverb, Delay, Pitch grave / aiguë, Mégaphone, Vibrato) et **Valeurs par défaut**.
  Le réglage est appliqué en direct, comme avant. Retour à la vue d'ensemble : flèche blanche en haut à gauche ou touche **Échap**.
* Les fenêtres de réglage propres à chaque plugin (graphiques du compresseur, du noise gate, du de-esser...) ont été retirées des 11 `.dll` intégrées (code mort : l'application n'appelait plus `SpectrAPO_OpenEditor` pour elles, et `user32` / `gdi32` ne sont plus liées) ; les plugins ajoutés à la main gardent leur fenêtre (**Ouvrir**, export optionnel `SpectrAPO_OpenEditor`).

## Langues (English / Français / Español / Deutsch)
* **Par défaut, SpectrAPO parle la langue de Windows** (langue d'affichage). Si cette langue n'est pas gérée, c'est l'**anglais**.
* Le bouton **globe + nom de la langue**, tout en haut à droite de la fenêtre, ouvre la liste *English, Français, Español, Deutsch* ; le changement est immédiat et **mémorisé**
  (`HKLM\SOFTWARE\SpectrAPO`, valeur `Language` : 0 = EN, 1 = FR, 2 = ES, 3 = DE). Une fois un choix fait, il remplace la langue de Windows.
* Tout est traduit : fenêtre principale, panneau de l'égaliseur, boîtes de dialogue (presets, raccourcis), menu de la zone de notification, boîte « Ajouter un plugin »
  et les curseurs de chaque plugin intégré (les `.dll` intégrées n'ont plus d'interface : tout est dans l'application).
* Le journal `spectrapo.log` reste en **français** (ce n'est pas de l'interface : c'est le fichier à envoyer pour le support).
* Dans le code, les textes restent écrits en français : le texte français sert de clé. `TR(L"texte français")` renvoie le texte de la langue choisie.
  * `common/Lang.h` : détection de la langue de Windows, choix mémorisé, fonction de recherche (partagé par l'application et les plugins).
  * `app/Strings.h` : toutes les traductions de `SpectrAPO.exe` (une ligne `{ fr, en, es, de }` par texte).
  * Un texte absent du tableau reste en français (rien ne plante) : pour corriger ou ajouter un texte, il suffit de modifier la ligne correspondante.

## Compiler (Visual Studio 2022 + SDK Windows 10/11, **x64**)
```
cmake -B build -A x64
cmake --build build --config Release
```
Résultat dans `build\bin` : `SpectrAPO.exe`, `SpectrAPO_APO.dll`, `gain.dll`, `equalizer.dll`, `reverb.dll`, `delay.dll`, `pitch.dll`, `megaphone.dll`, `vibrato.dll`, `deesser.dll`, `compressor.dll`, `noisegate.dll`, `noisesuppression.dll` (à garder dans le même dossier).

## Utiliser
1. Lance `SpectrAPO.exe` (droits administrateur demandés).
2. Choisis ton micro (clic sur le champ du micro) → **Installer sur ce micro** (le service audio redémarre, ~2 s).
   **Installer** n'est actif que si le micro n'est pas installé, **Désinstaller** que s'il l'est.
2b. **S'écouter** (sous Installer / Désinstaller) : active l'option Windows « Écouter ce périphérique » du micro choisi ; ta voix, avec les plugins, est jouée dans la sortie audio par défaut.
   Utilise un casque (sinon écho / larsen). Le réglage est celui de Windows : il reste en place après la fermeture de SpectrAPO (re-clique pour le couper).
3. Clique sur le **bouton rond** (micro + volume) : la fenêtre du gain s'ouvre. Clique / glisse sur les blocs
   (bas = −20 dB bleu, haut = +20 dB rouge), molette ou flèches pour affiner, double-clic = 0 dB. **Enregistrer** ferme la fenêtre du gain (le réglage est appliqué en direct).
4. **Égaliseur** (bouton rond sous le gain, 4 curseurs verts) : un clic ouvre / ferme, à droite de la fenêtre (elle s'élargit), le graphique
   et les curseurs de l'égaliseur (40 Hz → 16 kHz, 20 bandes, ±12 dB par bande ; clic / glisse, molette = 0,5 dB, double-clic = 0 dB).
   Entre deux bandes, le gain est interpolé en échelle logarithmique des fréquences, puis converti en filtre FIR.
   * Courbe verte épaisse : la **cible** = spectre moyen d'une voix parlée (LTASS, Byrne et al. 1994) x réponse du **micro cible**,
     ramené à 0 dB au maximum. Le bouton **Voix** (Moyenne / Homme / Femme) et le bouton **Micro** (plat, dynamique plat / présence / live)
     changent la cible d'un clic ; le choix est mémorisé.
   * Courbe bleue : ta voix en direct (apparaît quand tu parles, seuil -45 dBFS).
   * Courbe orange : ta voix moyenne (moyenne exponentielle, mémorisée entre deux sessions), alignée sur la cible
     (moyenne de l'écart entre 250 Hz et 2,5 kHz).
   * Courbe violette : ce que donnerait ta voix avec les réglages actuels de l'égaliseur.
   * Encadré **Écart vs cible** : écart moyen par zone (Graves, Bas-médiums, Médiums, Présence, Air), avant → après égaliseur.
   * **Auto-EQ** : *incrémental* — part des réglages actuels et n'ajoute que la correction qui reste (chaque clic affine le précédent).
     Chaque bande corrige l'écart moyen de sa zone, multiplié par la **Force Auto-EQ** (curseur 0-100 %, 50 % par défaut ; le curseur est mis à l'échelle : 80 % = l'ancien 30 %, donc 100 % reste doux) ;
     écarts restants < 0,5 dB ignorés ; jamais plus de ±6 dB (+3 dB au-dessus de 8 kHz) ; sous 100 Hz on coupe seulement ;
     gains arrondis à 0,5 dB. 3 s de voix minimum, plus tu parles, plus c'est juste.
     **EQ à zéro** remet les curseurs à 0 dB, **Oublier voix** efface la voix moyenne.
   Les courbes viennent de l'analyse faite dans l'APO : le micro doit être **installé** et l'égaliseur **Actif**. Windows ne traite le micro que si une application le capture : tant que le panneau est ouvert avec la courbe affichée, SpectrAPO ouvre lui-même un flux de capture silencieux (données jetées, rien enregistré ni rejoué), donc **« S'écouter » n'est plus nécessaire** pour voir ta voix et régler l'égaliseur.
   **L'analyse (et le minuteur de l'interface) ne tournent que tant que le panneau de l'égaliseur est ouvert, que la courbe est affichée** et que la fenêtre est visible : bouton **Afficher la courbe / Masquer la courbe** (affichée par défaut) ; masquée ou fermé, rien ne tourne en arrière-plan (les réglages des curseurs restent appliqués à ton micro). L'**Auto-EQ** a besoin d'une voix analysée : affiche la courbe et parle une fois (la voix moyenne est ensuite mémorisée).
   **Presets** : règle tes curseurs, clique sur **Enregistrer**, tape un nom dans la petite fenêtre ; la liste déroulante **Presets** les recharge, **Supprimer** efface le preset choisi (mémorisés dans `HKLM\SOFTWARE\SpectrAPO\EqPresets`).
5. **Raccourcis clavier** : la **Reverb** et le **Delay** ont chacun un bouton **Raccourci** (à côté de Actif / Inactif).
   Le **Pitch** en a deux : **Grave** et **Aiguë**. Appuyer sur le raccourci « Grave » applique le réglage de la voix grave (et active le Pitch) ; appuyer de nouveau le coupe ;
   appuyer sur le raccourci « Aiguë » bascule directement sur la voix aiguë (mêmes règles).
   Clique dessus, tape la combinaison voulue puis **Enregistrer** ; elle active / désactive le plugin, même quand SpectrAPO est réduit
   (mémorisée dans `HKLM\SOFTWARE\SpectrAPO`, valeurs `ReverbHotkey`, `DelayHotkey`, `PitchLowHotkey`, `PitchHighHotkey`). Deux raccourcis ne peuvent pas avoir la même combinaison.
   Le menu de l'icône de la zone de notification (clic droit) propose : **Ouvrir SpectrAPO**, **Lancer au démarrage de Windows** (case à cocher : crée / supprime une tâche planifiée « SpectrAPO » avec droits administrateur, le logiciel démarre alors réduit dans la zone de notification) et **Quitter**.
5b. **Ordre des plugins** : chaque plugin, intégré (en bas à gauche de sa carte) ou ajouté à la main (au début de sa ligne dans la liste), a un bouton **Ordre N**
   = sa position dans la chaîne (1 = le premier à traiter le son ; une seule numérotation pour tous). Clique dessus et choisis un numéro : le plugin prend cette place,
   les autres se décalent. Appliqué en direct et mémorisé (c'est l'ordre des slots dans `shared.bin`).
6. Plugins ajoutés à la main : **Ajouter un plugin**, puis **Ouvrir** (ou double-clic), **On / Off**, **Retirer**.
7. Dans Windows, vérifie que les « améliorations audio » du micro sont activées
   (Paramètres > Son > ton micro > Propriétés), sinon aucun APO n'est appliqué.

## Importer des plugins VST2 (.dll)
**Ajouter un plugin** accepte aussi les plugins **VST2 64 bits** (égaliseurs, compresseurs, réducteurs de bruit...).
* **Ouvrir le .dll** affiche la fenêtre d'origine du plugin. Les réglages sont appliqués en direct au micro.
* Si le plugin est sous `Program Files`, il est utilisé sur place ; sinon tout son dossier est copié dans
  `C:\ProgramData\SpectrAPO\plugins\vst_<nom>` (audiodg ne peut pas lire ton Bureau / tes Documents).
* Fonctionnent : plugins dont le son dépend de leurs **paramètres** (la grande majorité des effets).
  Ne fonctionnent pas / pas complètement : VST3, VST 32 bits, instruments, plugins dont l'état n'est pas dans les paramètres
  (presets propriétaires, réseaux de neurones chargés depuis un fichier...), plugins avec licence/ iLok.
* Un plugin qui plante est désactivé automatiquement (ligne « VST désactivé » dans `spectrapo.log`) sans faire tomber le service audio.
* Mono / stéréo : un micro mono est envoyé sur toutes les entrées du plugin ; la sortie 1 revient sur le micro.

## Écrire un autre plugin
Voir `common/SpectrAPOPlugin.h` : exporter `SpectrAPO_GetInfo`, `SpectrAPO_Create`, `SpectrAPO_Destroy`, `SpectrAPO_Process`
(et `SpectrAPO_OpenEditor` pour une interface). `plugins/gain/gain.cpp` sert d'exemple.
`SpectrAPO_Process` est appelé en temps réel : pas d'allocation, pas de verrou, pas d'E/S fichier.

## Données de l'égaliseur
`C:\ProgramData\SpectrAPO\eqspec.bin` : mémoire partagée écrite par `equalizer.dll` (dans audiodg) et lue par l'application
(spectre en direct, voix moyenne ; niveaux absolus en dB, tiers d'octave 63 Hz → 16 kHz). La voix moyenne est aussi sauvegardée dans
`HKLM\SOFTWARE\SpectrAPO\EqVoice2` ; la voix de référence, le micro cible et la force de l'Auto-EQ dans `EqVoiceType`, `EqMicProfile`, `EqAuto2`.

## En cas de problème
* Journal : `C:\ProgramData\SpectrAPO\spectrapo.log` (écrit par l'application et par l'APO dans audiodg ; au-delà de 1 Mo il passe
  en `spectrapo.old.log`). C'est le premier fichier à regarder (ou à m'envoyer). Si l'APO fonctionne tu dois y voir
  « LockForProcess: … canaux, … Hz » puis « plugin chargé (slot 0) ».
* **Mode d'effet** : toujours automatique. SpectrAPO choisit SFX si le pilote du micro définit déjà des effets modernes, sinon l'ancien mode GFX.
* Compile en **x64** uniquement (le CMake refuse un build 32 bits). Garde `SpectrAPO.exe`, `SpectrAPO_APO.dll`, `gain.dll`, `equalizer.dll`, `reverb.dll`, `delay.dll`, `pitch.dll`, `megaphone.dll`, `vibrato.dll`, `deesser.dll`, `compressor.dll`, `noisegate.dll` et `noisesuppression.dll` dans le même dossier.
* Mettre à jour un plugin : **Retirer** l'ancien, ferme éventuellement l'appli, puis **Ajouter un plugin**. Si l'ancienne copie est
  verrouillée, la nouvelle est copiée sous un nom unique dans `C:\ProgramData\SpectrAPO\plugins`.
* Si Windows 11 a l'« intégrité de la mémoire » (HVCI) / Secure Boot strict, un APO non signé peut être refusé.
* Discord : désactive son « contrôle automatique du gain » si tu veux que ton réglage soit respecté.
* **Désinstaller** restaure l'effet d'origine du micro, l'option « améliorations audio » et le propriétaire/permissions d'origine des
  clés de registre du micro (le tout sauvegardé dans `HKLM\SOFTWARE\SpectrAPO\Backup`). Les fichiers `Program Files\SpectrAPO\SpectrAPO_APO.dll`
  et l'enregistrement COM de l'APO restent en place (sans effet tant qu'aucun micro ne l'utilise).

## v21 (le nom du preset est effacé dès que les bandes sont modifiées à la main, par Auto-EQ ou remise à zéro, sans enregistrement)

## v20 (carte Égaliseur : nom du preset choisi, « Aucun preset » sinon)

## v19 (valeurs des cartes : Compresseur = seuil, Mégaphone = Mix, Vibrato = puissance du formant)

## v18 (logo Gain en barres, Suppression du bruit : défauts 20 % / 200 ms / 10 ms et « 0 % » au lieu de « Off », démarrage Windows renforcé)

## v17 (fond plus sombre, titre fin et espacé, graphiques sans chevauchement, plus de « Ordre N » sur les plugins ajoutés)

## v16
* Fond dégradé violet → bleu plus clair (fenêtre, menus, icône de l'application).
* Titre « SpectrAPO » : le « O » et l'onde forment un seul trait continu (pas de raccord), « O » rapproché du « P ».
* Vue « paramètres » du **Compresseur** et du **Noise Gate** : deux graphiques qui bougent avec les curseurs (courbe d'entrée / sortie et réponse dans le temps).
* Suppression du bruit : « Seuil de voix (VAD) » → **Sensibilité**, « Délai de grâce » → **Maintien**, « Grâce rétroactive » → **Anticipation vocale** (traduit en EN / ES / DE).


## Licence / License

SpectrAPO est distribué sous **licence MIT** : voir [`LICENSE`](LICENSE).
SpectrAPO is released under the **MIT License**: see [`LICENSE`](LICENSE).

Composants tiers / Third-party components:

| Composant / Component | Licence / License | Où / Where |
|---|---|---|
| [RNNoise](https://github.com/xiph/rnnoise) (Xiph.Org, Mozilla, J.-M. Valin) | BSD-3-Clause | `third_party/rnnoise/` (compilé dans `noisesuppression.dll`) |

Le texte complet des licences tierces est dans [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt), fourni aussi avec chaque release.
The full third-party license texts are in [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt), also shipped with every release.

## Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

* **Which files are signed**: only the binaries built from this repository (`SpectrAPO.exe`, `SpectrAPO_APO.dll`, the 11 plugin `.dll` files and the installer `SpectrAPO-Setup.exe`), produced by the GitHub Actions workflow [`build.yml`](.github/workflows/build.yml) from a tagged commit. No third-party binary is signed.
* **Roles**:
  * Committers and reviewers: [@Kqsper](https://github.com/Kqsper) and the repository contributors
  * Approvers: [@Kqsper](https://github.com/Kqsper)
* **Why admin rights and an APO**: SpectrAPO installs an *Audio Processing Object* (`SpectrAPO_APO.dll`) that the Windows audio engine loads into `audiodg.exe`, to process the microphone before applications receive it. Installing it requires administrator rights. **Uninstall** restores the original microphone configuration.

### Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. SpectrAPO does not contain any network code: it does not collect, send or receive any data, and has no telemetry. Settings, logs and sounds stay on your computer (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`).

## Installation (Windows 10/11, x64)

Download from the [Releases](../../releases) page:

* **`SpectrAPO-Setup.exe`** (recommended): installer. Installs SpectrAPO in `C:\Program Files\SpectrAPO\app`, adds a Start-menu shortcut (and an optional desktop icon) and an uninstall entry in Windows *Apps*. Available in English, Français, Español and Deutsch.
* **`SpectrAPO-<tag>-x64.zip`**: portable version. Unzip it anywhere and run `SpectrAPO.exe` (keep the 13 files in the same folder).

In both cases, then open SpectrAPO, choose your microphone and click **Install on this microphone** (see "Utiliser" above).

**Uninstalling**: first open SpectrAPO and click **Uninstall** on each microphone where it is installed (this restores the original microphone settings), then remove SpectrAPO from Windows *Apps*. The uninstaller removes the program and its "Start with Windows" task but keeps your settings (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`) and the APO copy in `C:\Program Files\SpectrAPO`, which is harmless once no microphone uses it.

## Releases

Pushing a tag such as `v22` runs the workflow [`build.yml`](.github/workflows/build.yml): it builds the 13 files in x64 Release, signs them with SignPath (once the project is approved and configured), builds the installer ([`installer/SpectrAPO.iss`](installer/SpectrAPO.iss), Inno Setup) from the signed files, signs the installer too, and publishes a GitHub release containing `SpectrAPO-Setup.exe`, `SpectrAPO-<tag>-x64.zip`, `THIRD-PARTY-NOTICES.txt` and `LICENSE`.
