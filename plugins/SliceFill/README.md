# Tahua SliceFill

Remplit les slices de l'Advanced Output avec de l'encre ou un liquide qui se répand depuis un point. Le front suit la forme : il longe les couloirs, tourne dans les angles et ne traverse jamais le vide à l'intérieur d'une même forme. La sortie est transparente en dehors du liquide : le contenu du layer n'est pas utilisé.

Comme les autres plugins Slice, l'effet lit le preset Advanced Output exporté en XML (`Documents/Resolume Arena/Presets/Advanced Output/*.xml`). Il prend la forme d'entrée (Input Map) de chaque Slice et Polygon activé, découpée par ses masks.

| | |
|---|---|
| **Type** | Effet |
| **ID FFGL** | `TE08` |
| **Fichier** | `TahuaSliceFill.dll` (Windows) / `TahuaSliceFill.bundle` (macOS) |

## Paramètres

| Nom | Type | Plage | Défaut | Description |
|---|---|---|---|---|
| Slices | Fichier (`.xml`) | | vide | Preset Advanced Output à lire. Slice Preset ne liste que les presets faits pour ce fichier. Vide, il les liste tous, et chacun utilise son fichier |
| Slice Preset | Liste | | All Slices | Sélection de slices faite dans Tahua Launcher, voir [SliceChase](../SliceChase/README.md#presets-de-slices). All Slices : toutes les slices du fichier ci-dessus |
| Mode | Liste | Each Slice / Merge | Each Slice | Ce qui est rempli, voir ci-dessous |
| Origin X / Origin Y | Standard (slider) | 0 – 1 | 0.5 | Point de départ, dans la composition (Merge) ou dans le rectangle de chaque slice (Each Slice). S'il tombe dans un vide, le liquide entre par les bords les plus proches tout autour |
| Outline | Case à cocher | | décochée | Ne remplit qu'une bande le long du bord intérieur de la forme. Le liquide court le long du contour, trous compris. En Merge, les bords entre slices voisines ne sont pas tracés |
| Thickness | Range | 1 – 200 | 12 | Outline : largeur de la bande, en pixels du layer |
| Animation | Liste | Manual / Fill / Fill + Drain | Fill + Drain | Manual suit le slider Fill. Fill remplit puis recommence à chaque cycle. Fill + Drain se vide aussi, depuis le même point |
| Fill | Range | 0 – 1 | 1 | Manual : niveau de remplissage, de vide à plein |
| Invert | Case à cocher | | décochée | Les slices partent pleines et le liquide les efface depuis Origin. Avec Fill + Drain, elles se remplissent ensuite à nouveau |
| Cycle Beats | Liste | 1 – 32 | 8 | Durée du cycle, calée sur le tempo de Resolume |
| Duration | Range | 0 – 1 | 0.5 | Part du cycle que prend le remplissage, et autant pour la vidange |
| Style | Liste | 7 styles | Ink | Aspect du liquide et de son front, voir [ci-dessous](#style) |
| Organic | Range | 0 – 1 | 0.5 | Irrégularité du front et de sa vitesse. À 0, le front est net et régulier |
| Scale | Range | 0.2 – 4 | 1 | Taille des irrégularités et de la texture, par rapport à la largeur de la forme |
| Softness | Range | 0 – 1 | 0 | Flou du front |
| Relief | Range | 0 – 1 | 0.5 | Force de la texture du style. À 0, la couleur est unie |
| Color | Couleur | | blanc | Couleur du liquide |
| Accent | Couleur | | orange | Deuxième couleur, utilisée par tous les styles, sauf Ink quand Emissive est à 0. Son alpha n'a pas d'effet |
| Spread | Liste | Flow / Blob | Flow | Façon dont le liquide avance, voir [ci-dessous](#spread). Sans effet avec Outline |
| Blob Thickness | Range | 0 – 1 | 0.8 | Blob : épaisseur des tentacules. De fins filaments à 0, de gros bras à 1 |
| Spread Speed | Range | 0 – 1 | 0.5 | Blob : vitesse à laquelle les tentacules grossissent pendant qu'ils avancent. À 0, ils gardent leur épaisseur jusqu'à ce qu'ils soient passés partout, puis remplissent le reste. À 1, tout se remplit juste derrière les pointes |
| Dispersion | Range | 0 – 1 | 0 | Fait déborder le liquide hors des slices, avec un bord irrégulier et des gouttes. À 1, il va jusqu'à 80 % du rayon de la forme (son plus grand cercle intérieur) |
| Extrude | Range | 0 – 1 | 0 | Volume arrondi, éclairé d'en haut à gauche. Plus il est haut, plus l'arrondi est large. Avec Cells, Pixel et Dots, chaque motif a son propre relief |
| Emissive | Range | 0 – 1 | 0 | Lumière propre d'Accent : elle vire au blanc là où elle est la plus forte, le relief d'Extrude ne l'assombrit pas, et elle éclaire un peu en avant du front (sauf Cells, Pixel et Dots). Donne aussi un bord Accent à Ink. Sans effet si Relief est à 0 |

### Mode

- **Each Slice** : chaque slice se remplit de son côté. Elles commencent et finissent toutes ensemble.
- **Merge** : les slices sélectionnées forment une seule grande forme. Le liquide passe de l'une à l'autre quand elles se touchent, ou presque (environ 8 pixels du layer). Il saute vers les parties séparées, les plus proches d'abord, pendant qu'il continue de remplir le reste.

Une même zone présente sur plusieurs écrans n'est remplie qu'une fois.

### Spread

- **Flow** : un front continu, comme de l'encre versée.
- **Blob** : des tentacules partent d'Origin, cherchent leur chemin dans la forme, se ramifient et grossissent en avançant, jusqu'à tout remplir. Scale règle leur taille et leur nombre (petit : beaucoup de branches fines), Organic leurs détours. Cells, Pixel et Dots le montrent moins : leurs motifs sont plus gros que les tentacules, surtout avec un petit Blob Thickness.

### Style

| Style | Aspect |
|---|---|
| Ink | Bord en fines veines, pigment en nuages |
| Frost | Cristaux en aiguilles, facettes et points qui scintillent |
| Plasma | Filaments Accent qui bougent sans arrêt |
| Burn | Liseré de braise Accent, bande carbonisée, puis la couleur. Des étincelles partent en avant du front |
| Cells | Cellules qui s'allument une par une, avec un éclat Accent |
| Pixel | Gros blocs ; quelques-uns clignotent en Accent, en avance sur le front, 4 fois par beat |
| Dots | Trame de points qui grossissent derrière le front, puis respirent. Avec Relief à 0, ils grossissent jusqu'à remplir la forme |

## Fonctionnement

- Les formes sont posées sur une grille (250 000 cellules environ, réparties entre elles). Le temps d'arrivée du liquide y est calculé de cellule en cellule, à l'intérieur de la forme (fast marching). Le shader n'a plus qu'à comparer ce temps au niveau de remplissage.
- Ce calcul est refait quand le preset, la sélection, Mode, Outline, Origin, Organic, Scale ou Spread changent. Il prend environ 50 à 100 ms (jusqu'à 150 ms en Blob) : **ne pas animer ces paramètres en continu**. Les autres peuvent l'être sans coût, Fill, Thickness, Blob Thickness, Spread Speed, Dispersion, Extrude et Emissive compris. Seule exception : la première fois que Dispersion ou Extrude quitte 0, un calcul est refait une fois.

## Compatibilité

- Resolume Arena / Avenue 7.4.0 ou plus récent (FFGL 2.x) : la liste de presets, remplie à la volée, en a besoin
- Windows 10/11 x64
- macOS 10.15 ou plus récent, Intel et Apple Silicon (binaire universel)

## Notes de version

### 1.2 — 2026-12-27
- Slice Preset : les slices se choisissent avec un preset fait dans Tahua Launcher, avec des groupes qui comptent comme une seule slice.
- Les cases à cocher Screens et Slices disparaissent. Une composition qui s'en servait affiche toutes les slices jusqu'à ce qu'un preset soit choisi.

### 1.1 — 2026-12-26
- Spread : le mode Blob, qui remplit les formes par des tentacules qui cherchent leur chemin, avec Blob Thickness pour leur épaisseur et Spread Speed pour la vitesse à laquelle ils grossissent.
- Dispersion : le liquide déborde des slices.
- Extrude : volume arrondi.
- Emissive : la couleur Accent éclaire.

### 1.0 — 2026-12-26
- Première version : modes Each Slice et Merge, Outline, Invert, sept styles.
