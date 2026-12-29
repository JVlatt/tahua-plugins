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
| Slices | Fichier (`.xml`) | | vide | Preset Advanced Output à lire. Slice Preset ne liste que les presets faits pour ce fichier. Vide, il les liste tous, et chacun utilise son fichier |
| Slice Preset | Liste | | All Slices | Sélection de slices faite dans Tahua Launcher, voir [ci-dessous](#presets-de-slices). All Slices : toutes les slices du fichier ci-dessus |
| Threshold | Range | 0 – 1 | 0.5 | Une slice s'allume quand la luminance moyenne du mask (× alpha) sur sa surface dépasse ce seuil |
| Reach | Range | 0 – 0.5 | 0 | Épaisseur de la zone qui allume les slices : chaque point de la slice prend le plus lumineux du mask à cette distance autour de lui (en hauteurs du mask). Une forme fine, un anneau par exemple, allume alors les slices qu'elle frôle. 0 : seulement ce qui est sous la slice |
| Fade In | Range | 0 – 10 s | 0 | Durée pour passer d'éteinte à allumée |
| Fade Out | Range | 0 – 10 s | 0 | Durée pour passer d'allumée à éteinte |
| Color | Couleur | | blanc | Couleur des slices allumées ; le reste est transparent |

### Presets de slices

Les sélections se font dans [Tahua Launcher](https://github.com/JVlatt/tahua-launcher), onglet **Sélections de slices**, et tous les plugins Slice et Stage3D les partagent. Chaque preset est fait pour un fichier Advanced Output, reconnu par son nom. Avec Slices rempli, la liste ne montre que les presets de ce fichier ; changer de fichier remet All Slices si le preset choisi n'est pas fait pour lui. Avec Slices vide, elle les montre tous, et en choisir un suffit.

- Un preset contient des **slices seules** et des **groupes**. Un groupe compte comme une seule slice : ici, il s'allume d'un bloc selon la moyenne du mask sur toute sa surface. Les interstices de moins de 3 pixels entre ses pièces sont refermés.
- Un groupe peut réunir des slices de plusieurs écrans.
- L'éditeur enregistre à chaque changement, et les plugins suivent en moins d'une seconde, Resolume ouvert.
- La composition retient le preset par identifiant : le renommer ou le déplacer ne change rien. S'il est supprimé, la liste affiche `(missing)` et rien n'est dessiné.
- Les slices sont retrouvées par nom d'écran et de slice, puis par identifiant Resolume si le nom a changé.

Les presets sont dans `Documents/Tahua/Slices/selections.xml`. Pour jouer sur une autre machine, copie ce fichier et le fichier Advanced Output. Le plugin prend le fichier du paramètre Slices s'il porte le bon nom, sinon il le cherche à son emplacement d'origine, puis sous le même nom dans `Documents/Resolume Arena/Presets/Advanced Output` (ou Avenue).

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

- Resolume Arena / Avenue 7.4.0 ou plus récent (FFGL 2.x) : la liste de presets, remplie à la volée, en a besoin
- Windows 10/11 x64
- macOS 10.15 ou plus récent, Intel et Apple Silicon (binaire universel)

## Notes de version

### 1.5 — 2026-12-27
- Slice Preset : les slices se choisissent avec un preset fait dans Tahua Launcher, avec des groupes qui comptent comme une seule slice.
- Les cases à cocher Screens et Slices disparaissent. Une composition qui s'en servait affiche toutes les slices jusqu'à ce qu'un preset soit choisi.

### 1.4 — 2026-12-13
- Reach : élargit la zone du mask qui allume les slices, pour qu'une forme fine (un anneau…) touche plus de slices.

### 1.3 — 2026-12-08
- Sélection plus fiable : quand Resolume renvoie d'un coup des valeurs qu'il gardait (en revenant sur le layer), les écrans et familles cochés ne changent plus tout seuls.

### 1.1 — 2026-11-02
- Familles de slices choisies par écran : une liste Screen dans le panneau Slices, et les cases à cocher n'agissent que sur l'écran choisi.

### 1.0 — 2026-10-27
- Première version : slices et polygons lus depuis un preset Advanced Output, découpage par les masks, sélection par cases à cocher des écrans et des familles de slices, seuil, fade in / fade out, couleur.
