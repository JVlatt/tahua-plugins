# Tahua SliceChase

Chaser de slices : la source du layer sert de mask, et chaque slice de l'Advanced Output s'allume quand le mask est assez fort sur sa surface.

Un plugin FFGL n'a pas accès aux slices de Resolume. On lui donne donc le preset Advanced Output exporté en XML (`Documents/Resolume Arena/Presets/Advanced Output/*.xml`). L'effet prend la forme d'entrée (Input Map) de chaque Slice et Polygon activé, formes concaves comprises, découpée par ses masks.

| | |
|---|---|
| **Type** | Effet |
| **ID FFGL** | `TE02` |
| **Fichier** | `TahuaSliceChase.dll` (Windows) / `TahuaSliceChase.bundle` (macOS) |

## Paramètres

| Nom | Type | Plage | Défaut | Description |
|---|---|---|---|---|
| Slices | Fichier (`.xml`) | | vide | Preset Advanced Output à lire. Sans fichier, la sortie est transparente |
| Threshold | Range | 0 – 1 | 0.5 | Une slice s'allume quand la luminance moyenne du mask (× alpha) sur sa surface dépasse ce seuil |
| Reach | Range | 0 – 0.5 | 0 | Épaisseur de la zone qui allume les slices : chaque point de la slice prend le plus lumineux du mask à cette distance autour de lui (en hauteurs du mask). Une forme fine, un anneau par exemple, allume alors les slices qu'elle frôle. 0 : seulement ce qui est sous la slice |
| Fade In | Range | 0 – 10 s | 0 | Durée pour passer d'éteinte à allumée |
| Fade Out | Range | 0 – 10 s | 0 | Durée pour passer d'allumée à éteinte |
| Color | Couleur | | blanc | Couleur des slices allumées ; le reste est transparent |
| Screens | Cases à cocher | | toutes cochées | Une case par écran du preset chargé (32 au maximum) |
| Slices › Screen | Liste | | premier écran | Écran dont les cases ci-dessous montrent les familles. La liste porte les noms des écrans du preset |
| Slices › Search | Texte | | vide | Recherche : seules les familles dont le nom contient ce texte (sans tenir compte des majuscules) ont une case. Vide, toutes s'affichent. Une famille masquée par la recherche garde son état coché ou décoché |
| Slices | Cases à cocher | | toutes cochées | Une case par famille de slices de l'écran choisi dans Screen (64 au maximum) : la décocher éteint cette famille sur cet écran seulement |

### Écrans et familles

Les cases sont construites à partir du XML chargé : elles portent les noms de ton Advanced Output, quel que soit le preset.

Une **famille** regroupe les slices dont le nom ne diffère que par le numéro final : `METAL_1` … `METAL_40` donnent `METAL`, `Wing 3` donne `Wing`, `EYE-02` donne `EYE`. Un nom sans numéro final forme sa propre famille.

Les familles se choisissent **écran par écran** : la liste Screen du panneau Slices choisit l'écran, et les cases montrent ses familles. Une famille présente sur plusieurs écrans peut être allumée sur l'un et éteinte sur l'autre. Une composition enregistrée avant ce choix par écran garde ses familles décochées éteintes sur tous les écrans ; recocher une de ces familles sur un écran la rallume sur cet écran seulement.

Ce qui est décoché est enregistré **par nom** dans la composition, pas par position. Les choix restent valables si le preset est réorganisé. Avec un autre preset, les noms qui n'y existent pas sont ignorés.

Au-delà de 32 écrans, ou de 64 familles sur un écran, les suivants n'ont pas de case et restent toujours actifs ; un message l'indique dans le log de Resolume. Pour les familles, Search permet d'atteindre celles qui dépassent : seules les 64 premières familles qui correspondent à la recherche ont une case.

## Fonctionnement

1. Chaque slice reçoit 64 points d'échantillonnage répartis dans sa forme. La moyenne du mask sur ces points donne sa valeur.
2. Au-dessus du seuil, la slice monte vers « allumée » en Fade In secondes ; en dessous, elle redescend en Fade Out secondes. Un fade interrompu repart de là où il en était.
3. Chaque slice est dessinée dans la couleur choisie, avec une opacité égale à son niveau.

### Masks

Les masks activés d'une slice (onglet Input de l'Advanced Output) découpent sa forme :
- un mask avec **Invert** activé (le réglage par défaut de Resolume) garde ce qui est à l'intérieur ;
- un mask sans Invert retire ce qui est à l'intérieur.

Plusieurs masks qui gardent s'additionnent ; les masks qui retirent s'appliquent ensuite. Le découpage est calculé une fois au chargement du XML.

Les coordonnées sont normalisées par la taille de composition enregistrée dans le XML. L'effet reste donc aligné même si le layer a une autre résolution.

## Compatibilité

- Resolume Arena / Avenue 7.4.0 ou plus récent (FFGL 2.x) : les cases à cocher renommées à la volée en ont besoin
- Windows 10/11 x64
- macOS 10.15 ou plus récent, Intel et Apple Silicon (binaire universel)

## Notes de version

### 1.4 — 2026-12-13
- Reach : élargit la zone du mask qui allume les slices, pour qu'une forme fine (un anneau…) touche plus de slices.

### 1.3 — 2026-12-08
- Sélection plus fiable : quand Resolume renvoie d'un coup des valeurs qu'il gardait (en revenant sur le layer), les écrans et familles cochés ne changent plus tout seuls.

### 1.1 — 2026-11-02
- Familles de slices choisies par écran : une liste Screen dans le panneau Slices, et les cases à cocher n'agissent que sur l'écran choisi.

### 1.0 — 2026-10-27
- Première version : slices et polygons lus depuis un preset Advanced Output, découpage par les masks, sélection par cases à cocher des écrans et des familles de slices, seuil, fade in / fade out, couleur.
