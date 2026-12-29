# Tahua AudioLink

Écoute un périphérique audio (une entrée, ou une sortie en loopback), analyse le son (kick, BPM, hats, basse, paliers d'intensité : calme, groove, montée) et pilote d'autres paramètres de Resolume en **OSC**. Les réglages se font dans une **fenêtre externe**, avec le spectre et les courbes en direct.

Le plugin capte le son lui-même et calcule sa propre FFT (2048 points, un spectre toutes les 10,7 ms à 48 kHz) : le paramètre FFT des plugins FFGL restait vide dans Arena 7.22.

| | |
|---|---|
| **Type** | Effet (laisse passer l'image sans la modifier) |
| **ID FFGL** | `TE05` |
| **Fichier** | `TahuaAudioLink.dll` (Windows) / `TahuaAudioLink.bundle` (macOS) |

## Mise en place

1. **Arena > Preferences > OSC** : activer *OSC Input* sur le port **7000**.
2. Poser **Tahua AudioLink** sur la composition (ou sur un calque toujours actif). Le plugin n'analyse que lorsque Resolume l'affiche.
3. Cliquer **Editor** : la fenêtre s'ouvre. En haut à droite, choisir le **son analysé** :
   - une **entrée** : carte son (de préférence la sortie booth ou rec de la table), Voicemeeter Out, micro du PC en dépannage ;
   - une **sortie** : ce qui est joué sur ce périphérique, capté en loopback (haut-parleurs, Voicemeeter Input...).
   Le choix est gardé pour les sessions suivantes (`Documents/Tahua/AudioLink/audio.xml`). Il peut partager le périphérique avec Resolume.
4. Pendant la balance, sur un passage qui groove, cliquer **Calibrer** (10 s) : les niveaux et la référence de force du kick se réapprennent.
5. Pour chaque sortie, coller l'adresse OSC du paramètre visé. Dans Arena, le mode *Edit OSC* (menu Mapping) affiche l'adresse de chaque paramètre.

## Ce que le plugin détecte

- **Kick, mesuré sur le son lui-même** (pas sur la FFT) : trois filtres séparent le **sub** (40–90 Hz, le corps), le **punch** (90–200 Hz, la chute de hauteur) et le **clic** (2–5 kHz). Une enveloppe rapide contre une enveloppe lente trouve chaque attaque à la milliseconde près, puis les trois niveaux sont mesurés sur 20 ms. Une fois le tempo trouvé, seules les attaques qui tombent sur la grille des temps comptent, ce qui écarte la basse roulante.
- **Force du kick** (0 – 1) : le corps de chaque kick (sub + punch) comparé aux kicks les plus forts entendus jusque-là (1 = aussi fort, 0 = 12 dB en dessous). La référence monte tout de suite et ne redescend que très lentement : le kick plein du groove vaut 1, un kick d'intro plus doux ou étouffé vaut moins. Au tout début, avant le premier vrai groove, les premiers kicks servent de référence : **Calibrer** sur un passage qui groove la réapprend. **Étouffé** : le kick a perdu son clic (8 dB de moins que les kicks pleins, rapporté à son corps).
- **BPM et position dans la mesure** : les attaques sont repliées sur la durée d'un temps ; le bon tempo est celui qui les empile toutes au même endroit. Plage de recherche réglable (125 – 180 par défaut). **Pour le psycore et le hi-tech (180 – 220 BPM), régler la plage dans le preset**, par exemple 150 – 230 : hors de la plage, le tempo n'est jamais trouvé.
- **Hats, basse, lead, énergie** : niveau de chaque bande (0 – 1, auto-gain) et attaques.
- **Paliers d'intensité** : à chaque instant, la musique est rangée dans l'un de trois paliers. Les **percs** se lisent au mouvement des aigus : des attaques le rendent irrégulier, un riser ou une nappe le gardent régulier, et sans aigus il est nul. Mesuré en dB, il ne dépend pas du volume d'entrée.
  - **Calme** : un kick attendu qui ne tombe pas alors que le reste du son (médiums, aigus) baisse aussi, aussitôt ; pas de kick du tout ; un kick seul, sans percs ni aigus ; un kick avec des percs clairsemées (moins de 2 attaques par temps, aigus discrets) ; un kick doux (force sous 0,75) ; ou un kick **décalé** : la plupart des kicks forts tombent à côté de la grille, à un temps d'écart (deux tracks mélangées ; un roll ne compte pas).
  - **Groove** : kick et percs, le reste du temps (les moments les plus intenses compris).
  - **Montée** : le kick sans percs sous des aigus qui montent (riser, nappe). Elle tient jusqu'au break, tant que des aigus restent.

  Le kick « manque » dès qu'un kick attendu (1,5 temps sans kick) ne vient pas et que le reste du son baisse de 6 dB, ou quand aucun kick franc n'est venu depuis 3 temps et que son niveau a vraiment chuté. Il ne revient qu'avec un vrai kick. Une attaque bien plus faible que les kicks entendus (force sous 0,2) ne compte pas comme un kick. Un palier doit tenir une mesure (4 temps) avant de s'afficher. Exceptions immédiates : le **break** (kick coupé avec le son, ou disparu 20 dB sous son niveau depuis une mesure) et le **retour du kick**. Après un break court, le palier d'avant revient ; après un long, celui qu'on entend. Le **drop**, kick plein qui revient après la coupure d'une montée (ou après au moins 16 temps sans kick), repasse en Groove et fait le temps 1 de la mesure (Resolume est resynchronisé).


## La fenêtre

- **En-tête** : BPM (vert quand il est calé), position dans la mesure, palier en cours, boutons *Tap / Resync*, *Drop !* (la mesure repart de ce temps, en Groove), *Calme !* (calme forcé), *Calibrer*, *Enregistrer*, choix du preset.
- **Spectre** : choisir une bande (Kick, Basse, Hats, Lead) puis glisser ses bords. La ligne horizontale est le **seuil de silence**.
- **Courbes** : niveau des bandes sur les 4 à 30 dernières secondes, kicks (rouge), hats (bleu), grille des temps et des mesures, paliers en fond (cyan = calme, orange = montée ; rien en groove).
- **Piste des kicks** : une barre par kick, aussi haute que sa force ; orange quand il est étouffé. La force du dernier kick s'affiche aussi sous le BPM.
- **Sorties OSC** : une ligne par sortie, avec sa valeur en direct et un bouton *Test*.
- **Réglages** : cible OSC, plage de BPM, anticipation, durée du calme forcé, OSC envoyé au début de chaque palier (par exemple `/composition/columns/3/connect`).

Chaque modification s'applique tout de suite et le preset est enregistré une seconde après.

### Sorties

| Réglage | Rôle |
|---|---|
| Source | Énergie, Kick, **Force du kick**, Basse, Hats, Lead, Bande perso (Hz au choix), Temps (prédit), Phase temps, Phase mesure, Calme, Groove, Montée (1 pendant le palier), **Intensité**, **Tous les kicks** |
| Mode | **Suivre** la valeur, **Impulsion** (flash qui retombe à chaque événement ; avec Force du kick, le flash est aussi fort que la frappe), **Pas à pas** (avance d'un cran à chaque événement : couleurs, positions) |
| Min / Max | Valeurs envoyées (Resolume attend 0 – 1) |
| Attaque / Relâche / Retombée | Lissage (Suivre) ou durée du flash (Impulsion) |
| Courbe | < 1 réagit plus tôt, > 1 ne garde que les pics |
| 1 coup sur | Ne réagit qu'à un événement sur N. Pour la source Temps, compté depuis le temps 1 : « 4 » tombe sur chaque début de mesure |
| Intensité par palier | Force de la sortie en Calme / Groove / Montée (0 = coupée) |

La source **Intensité** envoie la valeur du palier en cours, réglée dans la ligne *Niveau par palier* : par défaut 0,1 en calme, 0,5 en groove, 1 en montée. Elle se règle en *Suivre* ; l'attaque et la relâche (300 ms / 1,5 s quand on choisit la source) adoucissent les passages d'un palier à l'autre.

La source **Tous les kicks** tape sur chaque frappe du kick, y compris les rolls et les kicks hors de la grille des temps : toute attaque dans le grave dont la force atteint 0,85 (par rapport aux kicks les plus forts entendus). En *Impulsion*, le flash est aussi fort que la frappe. Mesuré sur les sets du banc, elle trouve 70 à 85 % des frappes selon le style (moins en goa et en psycore). Un kick étouffé, plus faible, ne la déclenche pas. Les rolls en doubles croches dépassent 8 flashes par seconde : relever *Flashes max* dans les réglages pour les voir tous.

La source **Temps** est déclenchée en avance de l'**anticipation** (40 ms par défaut) pour compenser la latence audio + vidéo : c'est la meilleure source pour les flashes sur le kick. À régler une fois à la balance.

## Paramètres (dans Resolume, mappables en MIDI)

| Nom | Type | Défaut | Description |
|---|---|---|---|
| Editor | Bouton | | Ouvre la fenêtre (Windows) |
| Preset | Options | 1 | Preset 1 à 8, fichiers `Documents/Tahua/AudioLink/preset<N>.xml` |
| Sensitivity | Range 0 – 1 | 0.5 | Sensibilité des attaques |
| Intensity | Range 0 – 1 | 1 | Multiplie toutes les sorties Suivre / Impulsion |
| AutoScenes | Booléen | on | Paliers détectés automatiquement. Off : seulement par ForceDrop / ForceBreak |
| ForceDrop | Bouton | | Drop : passe en Groove, la mesure repart de ce temps |
| ForceBreak | Bouton | | Passe en Calme (12 temps au moins) |
| Tap | Bouton | | Marque le temps 1 ; plusieurs taps règlent aussi le tempo |
| Freeze | Booléen | off | Fige les sorties |
| Bypass | Booléen | off | N'envoie plus d'OSC |
| Record | Booléen | off | Enregistre le son (`.wav`) et les spectres analysés (`.taf`) dans `Documents/Tahua/AudioLink/recordings` |

## Replay : étudier un enregistrement

En haut de la fenêtre, passer de **Direct** à **Replay** :

1. Choisir un enregistrement (les plus récents en premier ; un `.wav` cache le `.taf` enregistré avec lui), puis **Analyser**. Toute la track passe dans l'analyse, avec les réglages actuels, en quelques secondes. Après un changement de réglage, analyser à nouveau.
2. **Lecture / Pause** (barre d'espace), **-5 s / +5 s** (flèches : 2 s), vitesse **x0.25 à x4**. Le son est joué à x1 pour un `.wav`.
3. La **vue d'ensemble** montre toute la track : la courbe du kick et le bandeau des phases détectées. Cliquer ou glisser la ligne blanche pour se déplacer.

Tout le reste de la fenêtre (BPM, phase, spectre, courbes, piste des kicks, sorties) montre alors l'enregistrement à la position de lecture. Le plugin continue d'analyser le son en direct en arrière-plan ; les boutons Tap, Drop, Calme, Calibrer et Enregistrer, qui agissent sur le direct, sont désactivés pendant le replay.

Sur la ligne de temps, en direct comme en replay, le **bandeau du haut** nomme chaque palier détecté (Calme, Groove, Montée).

## Enregistrements et banc de test

Le bouton *Enregistrer* écrit le son capté (`.wav`, mono 16 bits) et les spectres analysés (`.taf`). Le `.wav` rejoue toute la chaîne, détecteur de kick compris ; le `.taf` seulement l'analyse des spectres (kicks lus sur la FFT). N'importe quel `.wav` (une track exportée, par exemple) se rejoue aussi.

```
AudioLinkReplay <fichier.wav ou .taf> [minBpm maxBpm]
AudioLinkReplay --synth [bpm] [minBpm maxBpm]   # faux morceau psytrance en son : kick doux / plein / étouffé, basse roulante, breakdown, drop
AudioLinkReplay --devices                       # liste les entrées et sorties audio
AudioLinkReplay --capture ["nom"] [out]          # écoute 5 s un périphérique ("out" = une sortie) et affiche le niveau
AudioLinkEditorDemo [bpm] [secondes]             # la fenêtre, alimentée par le faux morceau
AudioLinkEditorDemo --live [secondes]            # la fenêtre, alimentée par le périphérique choisi
AL_REPLAY="fichier.wav|240" AudioLinkEditorDemo --live   # la fenêtre ouverte en replay sur ce fichier, à 4:00
```

Les outils sont compilés dans `build/<preset>/tools/` et ne sont pas livrés.

### Calibration sur des sets entiers

Les seuils par défaut sont réglés sur des sets DJ complets, sans annotation à la main :

1. Déposer les sets (`.wav`) dans `Documents/Tahua/AudioLink/Calibration/<sous-genre>/`.
2. Séparer la batterie de chaque set avec [Demucs](https://github.com/facebookresearch/demucs) (environ 1 min 30 par heure de son sur une RTX 4080) :
   ```
   python -m demucs --two-stems=drums -d cuda -o build/calib-cache --filename "{track}/{stem}.{ext}" <sets...>
   ```
3. `AudioLinkCalibrate <dossier Calibration> build/calib-cache/htdemucs [--sweep | --compare]`

Sur la batterie seule, les kicks se lisent proprement et le set est connu d'avance : la référence (kicks, tempo, breaks, breakdowns de 16 temps ou plus) se construit en regardant avant et après. Le son complet passe ensuite dans l'analyse, comme en direct, et chaque point est noté : kicks, BPM, kick qui manque (breaks, breakdowns), phase juste seconde par seconde, stabilité des paliers. Les paliers eux-mêmes ne sont pas notés : il n'y a pas de référence pour eux. `--sweep` cherche les meilleurs seuils, `--compare` compare les réglages d'origine aux actuels. `AL_ONLY=Groovy,Forest` limite aux sous-genres choisis. Les drops ne sont pas notés : la batterie seule ne suffit pas à les reconnaître.

Réglages actuels, sur 16 sets de 14 sous-genres (environ 23 h ; réglés sur 9 sets, les 7 autres servent de contrôle) :

| | Avant calibration | Après |
|---|---|---|
| Kicks trouvés (F1) | 38 % | 80 % |
| BPM juste (temps avec kick) | 25 % | 87 % |
| Breakdowns reconnus (F1) | 35 % | 59 % |
| Phase juste, seconde par seconde | 57 % | 84 % |

Points faibles connus : le psycore (kicks à 42 %) et les breakdowns en forest (44 %).

## À vérifier dans Arena

- Les adresses `/composition/tempocontroller/tempo` (valeur 0 – 1 pour 20 – 500 BPM) et `/composition/tempocontroller/resync`.

## Compatibilité

- Resolume Arena / Avenue 7.3.1 ou plus récent (FFGL 2.x)
- Windows 10/11 x64
- macOS 10.15 ou plus récent : **la capture audio et la fenêtre ne sont pas encore écrites**. Le plugin se charge, mais n'entend rien.

## Notes de version

### 1.0 — 2026-11-17
- Première version.
