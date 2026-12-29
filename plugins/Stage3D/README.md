# Tahua Stage3D

Vue 3D en perspective de l'Advanced Output : chaque écran devient un plan placé dans l'espace, et ses slices y sont dessinées à leur position de sortie, avec la source du layer projetée dessus via leur Input Map. Une caméra en orbite autour de l'origine de la scène regarde l'ensemble, et les slices peuvent être extrudées en volume.

Comme [SliceChase](../SliceChase/README.md), l'effet lit le preset Advanced Output exporté en XML (`Documents/Resolume Arena/Presets/Advanced Output/*.xml`), et les slices affichées se choisissent avec les mêmes presets.

| | |
|---|---|
| **Type** | Effet |
| **ID FFGL** | `TE03` |
| **Fichier** | `TahuaStage3D.dll` (Windows) / `TahuaStage3D.bundle` (macOS) |

## Paramètres

| Nom | Type | Plage | Défaut | Description |
|---|---|---|---|---|
| Slices | Fichier (`.xml`) | | vide | Preset Advanced Output à lire. Slice Preset ne liste que les presets faits pour ce fichier. Vide, il les liste tous, et chacun utilise son fichier |
| Slice Preset | Liste | | All Slices | Sélection de slices faite dans Tahua Launcher, voir [SliceChase](../SliceChase/README.md#presets-de-slices). All Slices : toutes les slices du fichier ci-dessus |
| Mode | Liste | Texture, Color, Chase | Texture | Ce qu'affichent les slices, voir plus bas. Seuls les réglages du mode choisi sont affichés |
| Threshold | Range | 0 – 1 | 0.5 | *Chase* : une slice part vers sa cible quand la luminance moyenne du layer (le mask) sur sa surface dépasse ce seuil |
| Reach | Range | 0 – 0.5 | 0 | *Chase* : épaisseur de la zone qui déclenche les slices : chaque point de la slice prend le plus lumineux du layer à cette distance autour de lui (en hauteurs du layer). Une forme fine, un anneau par exemple, allume alors les slices qu'elle frôle. 0 : seulement ce qui est sous la slice |
| Smooth | Range | 0 – 10 s | 0 | *Chase* : durée du trajet vers la cible, et du retour à la position d'origine |
| Curve | Liste | Linear, Smooth, Elastic, Bounce | Linear | *Chase* : façon dont les slices suivent le trajet. Linear : à vitesse constante. Smooth : elles accélèrent puis freinent, sans dépasser. Elastic : elles dépassent leur cible (et leur position d'origine au retour) et reviennent en oscillant. Bounce : elles tombent sur leur cible et rebondissent dessus. Avec Smooth à 0, la courbe fait tout le trajet ; si le mask change en plein mouvement, les slices repartent avec leur élan |
| Elasticity | Range | 0 – 1 | 0.5 | *Chase* : Elastic : ampleur et durée des oscillations (0 : aucun dépassement). Bounce : hauteur des rebonds |
| Speed | Range | 0.5 – 8 Hz | 2 | *Chase* : vitesse du mouvement pour Smooth, Elastic et Bounce |
| Move Preset | Liste | Pop Out, Flip, Fall, Zoom, Shrink, Tilt, Lift, Assemble, Disassemble | Choose... | *Chase* : mouvement tout fait : règle Move, Rotate, Scale, Scatter, Invert, Curve, Elasticity et Speed (à retoucher ensuite si besoin), puis revient sur Choose... Assemble : au repos, chaque pièce est un peu décalée et tournée, chacune dans sa direction, et se remet en place quand elle s'active. Disassemble : l'inverse, les pièces quittent leur place quand elles s'activent |
| Move X, Y, Z | Range | -1 – 1 | 0, 0, 0.2 | *Chase* : décalage de la slice à sa cible, dans les axes de son écran (Z vers l'avant), en hauteurs d'écran |
| Rotate X, Y, Z | Range | -180 – 180° | 0 | *Chase* : rotation de la slice à sa cible, autour de son centre (ordre Z, X, Y) |
| Scale | Range | 0 – 3 | 1 | *Chase* : échelle de la slice à sa cible, autour de son centre |
| Scatter | Range | 0 – 1 | 0 | *Chase* : chaque slice part dans sa propre direction, tirée au hasard : Move et Rotate deviennent l'amplitude maximale sur chaque axe, dans un sens ou dans l'autre. 0 : toutes les slices font le même mouvement |
| Invert | Case à cocher | | décochée | *Chase* : les slices sont déplacées (Move, Rotate, Scale) quand le mask est éteint, et reviennent à leur place quand il s'allume |
| Backdrop | Range | 0 – 1 | 0.2 | Opacité du fond gris de chaque écran ; 0 le masque |
| Extrude | Range | 0 – 1 | 0 | Épaisseur des slices, en hauteurs d'écran. La face avant reste sur le plan de l'écran et le volume part vers l'arrière ; le fond gris passe derrière. Les côtés et le dos sont ombrés |
| **Material** | | | | |
| Base Color | Couleur | | gris foncé | Matière des slices (faces avant, côtés et dos), dans tous les modes, au fini satiné : un léger reflet doux d'un studio fixe autour de la scène (teinté par Ambient Color), plus marqué sur les faces vues de biais, et un reflet large de la lumière ponctuelle. Éclairée par l'éclairage de base, la lumière ponctuelle et, en *Texture*, la lueur des autres slices. Son alpha est l'opacité de la matière ; à 0 en *Texture*, seule la lueur du layer reste, sur fond transparent |
| Emissive | Range | 0 – 2 | 1 | *Texture* : intensité de la lueur du layer, ajoutée par-dessus la matière sans être éclairée. Les parties transparentes ou sombres du layer brillent peu. Au-delà de 1, la texture est surexposée |
| Emissive Color | Couleur | | blanc | *Texture* : teinte de la lueur, et de la lumière qu'elle projette. Son alpha l'atténue comme Emissive |
| Bounce | Range | 0 – 10 | 2 | *Texture* : force de la lumière que la lueur projette sur la matière autour d'elle (faces avant voisines, côtés extrudés). 0 la coupe (et son coût) |
| Spread | Range | 0 – 0.5 | 0.05 | *Texture* : distance jusqu'où la lueur éclaire, en hauteurs du layer |
| Gradient | Liste | None, Vertical, Horizontal, Diagonal, Radial, Depth | None | Dégradé de la couleur des slices (Base Color) vers Color 2. Vertical, Horizontal, Diagonal et Radial suivent la position sur l'écran ; Depth va de la face avant (première couleur) au fond de l'extrusion (Color 2) |
| Variation | Liste | None, Alternate, Random Hue, Family Hue, Random Mix | None | Couleur différente par slice. Alternate : une slice sur deux prend Color 2. Random Hue : chaque slice tourne sa teinte au hasard. Family Hue : même chose, mais une teinte par famille de slices. Random Mix : chaque slice prend une nuance au hasard entre sa couleur et Color 2. Se combine avec Gradient |
| Color 2 | Couleur | | bleu | Seconde couleur du dégradé et des variations. Son alpha règle l'opacité à son bout du dégradé |
| Edge Width | Range | 0 – 10 | 0 | Épaisseur des arêtes, en pixels (pour une sortie de 1080 de haut) : le contour de chaque slice devant et au fond de l'extrusion, et ses coins marqués entre les deux (les courbes n'en ont pas). 0 les masque |
| Edge Color | Couleur | | blanc | Couleur des arêtes ; son alpha les atténue |
| Edge Glow | Range | 0 – 1 | 0 | Halo lumineux autour des arêtes |
| See Through | Range | 0 – 1 | 0.3 | Opacité des arêtes cachées derrière les slices, vues à travers elles comme en rayons X. 0 ne montre que les arêtes visibles. Avec des slices transparentes, toutes les arêtes se voient |
| **Light** | | | | |
| Light Preset | Liste | Neutral, Top, Warm & Cool, Beat Pulse | Choose... | Éclairage tout fait : règle tous les paramètres de Light, animation comprise (à retoucher ensuite si besoin), puis revient sur Choose... Neutral remet l'éclairage par défaut. Top : lumière presque au zénith. Warm & Cool : principale orangée, ambiance bleutée. Beat Pulse : lumière ponctuelle qui flashe à chaque temps |
| Key Angle | Range | -180 – 180° | 35° | Direction de la lumière principale autour de l'axe vertical : 0 de face (côté caméra par défaut), positif vers la droite, 180 de dos. Fixe dans la scène : chaque face prend une teinte selon son orientation |
| Key Height | Range | -90 – 90° | 45° | Hauteur de la lumière principale : 0 à l'horizon, 90 au zénith, négatif par en dessous |
| Key Intensity | Range | 0 – 3 | 1 | Force de la lumière principale. 0 l'éteint |
| Key Color | Couleur | | blanc | Teinte de la lumière principale. Son alpha l'atténue comme Key Intensity |
| Ambient | Range | 0 – 1 | 0.5 | Lumière d'ambiance, venue de partout, un peu plus forte par au-dessus que par en dessous. Elle éclaire aussi les faces que la lumière principale n'atteint pas, et règle la force du reflet satiné. 0 l'éteint : seules la lumière principale et la lumière ponctuelle éclairent |
| Ambient Color | Couleur | | blanc | Teinte de l'ambiance et du reflet satiné. Son alpha l'atténue comme Ambient |
| Softness | Range | 0 – 1 | 0 | Adoucit l'éclairage : la lumière principale et la lumière ponctuelle enveloppent les faces au lieu de s'arrêter net, et la lumière ponctuelle porte plus loin |
| Point X, Y, Z | Range | -2 – 2 | 0, 0.5, 1 | Position de la lumière ponctuelle dans la scène (repère de la scène, pas affecté par Total) |
| Point Intensity | Range | 0 – 5 | 0 | Puissance de la lumière ponctuelle, ajoutée par-dessus ; elle diminue avec le carré de la distance. 0 l'éteint |
| Point Color | Couleur | | blanc | Teinte de la lumière ponctuelle, et de son reflet sur les slices. Son alpha l'atténue comme Point Intensity |
| Animation | Liste | None, Orbit, Sweep, Pulse, Strobe | None | Anime la lumière ponctuelle par-dessus ses réglages, en rythme avec le tempo de Resolume. Orbit : tourne autour de l'axe vertical passant par l'origine (à la distance donnée par X et Z). Sweep : balaie de gauche à droite. Pulse : flash à chaque cycle, qui s'éteint ensuite. Strobe : allumée seulement au début de chaque cycle |
| Animation Rate | Liste | 4 Bars … 1/4 Beat | 1 Bar | Durée d'un cycle d'animation, calée sur la mesure de Resolume |
| Animation Amount | Range | 0 – 1 | 1 | Force de l'animation : amplitude du balayage, profondeur des flashs. Sans effet sur Orbit |
| **Camera** | | | | |
| Yaw | Range | -180 – 180° | 0 | Rotation de la caméra autour de l'axe vertical passant par l'origine |
| Pitch | Range | -89 – 89° | 0 | Hauteur de la caméra |
| Distance | Range | 0 – 10 | 2.5 | Cadrage : la hauteur vue à l'origine est celle qu'un champ de 45° voit à cette distance (en unités de scène). Le cadrage ne s'adapte pas au contenu : il ne dépend que des réglages de la caméra |
| Perspective | Range | 0 – 1 | 0.5 | 0 = vue plate (orthographique), 1 = perspective forte (champ de 90°). La caméra avance ou recule pour garder le cadrage : seul l'effet de profondeur change |
| Depth Fade | Range | 0 – 1 | 0 | Assombrit les slices avec leur distance à la caméra : rien au point le plus proche de la scène, jusqu'à Depth Fade au plus loin (1 : noir). Aide à voir ce qui est devant |
| **Placement** | | | | |
| Total X, Y, Z | Range | -1 – 1 | 0 | Déplace tous les écrans ensemble, en plus de leur placement propre |
| Total Rot X, Y, Z | Range | -180 – 180° | 0 | Tourne tous les écrans ensemble autour du centre de l'ensemble (le milieu de la boîte qui englobe les slices, avec leur décalage Z et leur extrusion, et les backdrops visibles, sans les mouvements du Chase ; ordre Z, X, Y) |
| Total Size | Range | 0.05 – 10 | 1 | Agrandit ou réduit tout l'ensemble autour de son centre |
| Edit Screen | Liste | | | Écran que modifient les réglages ci-dessous. La liste porte les noms des écrans du preset |
| X, Y, Z | Range | -1 – 1 | | Position du centre de l'écran, sur son plan d'origine (la face avant des slices), quelle que soit l'extrusion. Y vers le haut |
| Rot X, Rot Y, Rot Z | Range | -180 – 180° | 0 | Rotation de l'écran (appliquée dans l'ordre Z, X, Y) |
| Size | Range | 0.05 – 10 | 1 | Hauteur de l'écran ; la largeur suit le ratio de sa sortie |
| Slices › Screen | Liste | | premier écran | Écran dont les réglages ci-dessous montrent les familles. La liste porte les noms des écrans du preset |
| Slices › Search | Texte | | vide | Recherche : seules les familles dont le nom contient ce texte (sans tenir compte des majuscules) ont un réglage |
| *famille* Z | Range | -1 – 1 | 0 | Un réglage par famille de slices sélectionnée, ou par groupe, de l'écran choisi dans Screen (64 au maximum) : avance (positif) ou recule la famille sur l'écran choisi, en hauteurs d'écran, dans l'axe Z de l'écran. Enregistré par nom d'écran et de famille ; le mouvement Chase part de cette position |

### Modes

- **Texture** : chaque slice montre la partie du layer couverte par son Input Map, comme sur la sortie réelle. Le layer y est émissif : il brille par-dessus la matière des slices (Base Color), et sa lueur déborde sur ce qui l'entoure : chaque face est éclairée par le layer flouté (rayon Spread) autour de l'endroit où elle le lit. Les faces avant proches d'une zone lumineuse s'éclairent en dégradé, et les côtés extrudés prennent la lumière là où elle atteint le contour de la slice. Le débordement suit la disposition du layer, pas les distances de la scène, et ne projette pas d'ombre. Pour un rendu « matière sombre éclairée par la texture », mettre Key Intensity et Ambient à 0 et prendre une Base Color claire : seule la lueur l'éclaire.
- **Color** : chaque slice est faite de sa matière (Base Color et le reste de Material), sans le layer.
- **Chase** : le layer sert de mask et les slices, toutes visibles, sont faites de leur matière (Base Color et le reste de Material), sans le layer. Comme dans SliceChase, chaque slice a un niveau de 0 à 1 : il monte vers 1 en Smooth secondes quand la luminance moyenne du mask sur sa surface dépasse le seuil, et redescend aussi en Smooth secondes sinon. Ce niveau fait passer la slice de son transform d'origine à sa cible (Move, Rotate et Scale combinés) : à 0.5, elle est à mi-chemin. Les mouvements se font dans les axes de l'écran, autour du centre de chaque slice, et suivent l'écran s'il est déplacé ou tourné.

### Placement des écrans

Tant qu'un écran n'a pas été réglé, il est centré sur l'origine (X = Y = 0), 1 unité de haut, face à la caméra par défaut, et les écrans sont empilés en Z dans l'ordre du preset, du premier devant au dernier au fond, espacés de 0.1. Dès qu'un de ses réglages est modifié, sa position complète est enregistrée **par nom** dans la composition : elle survit à un preset réorganisé, et les noms absents du preset sont ignorés.

Les réglages de placement par écran ne sont pas animables : ils éditent l'écran choisi dans Edit Screen. Les réglages Total et la caméra, eux, sont animables comme n'importe quel paramètre.

## Fonctionnement

- Les **Slices** sont projetées de leur Input Rect vers leur Output Rect par une homographie. Le warper Bezier n'est pas pris en compte.
- Les **Polygons** sont découpés en triangles suivant leur contour d'entrée ; chaque triangle est placé sur le triangle correspondant du contour de sortie.
- Les masks découpent les formes comme dans SliceChase.
- Chaque écran a les proportions de sa sortie (taille de l'Output Device virtuel ou de l'écran physique dans le XML).
- Un tampon de profondeur ordonne les slices et leurs volumes ; les fonds gris, semi-transparents, sont dessinés ensuite, du plus loin au plus proche.
- Quand les slices sont transparentes (alpha de Base Color sous 1), slices et fonds sont tous dessinés du plus loin au plus proche, triés par leur centre, pour que chacun laisse voir ce qui est derrière lui. Deux slices qui se croisent, ou les déplacements du mode Chase, peuvent encore s'afficher dans le mauvais ordre.

## Compatibilité

- Resolume Arena / Avenue 7.4.0 ou plus récent (FFGL 2.x) : les listes et réglages renommés à la volée en ont besoin
- Windows 10/11 x64
- macOS 10.15 ou plus récent, Intel et Apple Silicon (binaire universel)

## Notes de version

### 1.8 — 2026-12-27
- Slice Preset : les slices se choisissent avec un preset fait dans Tahua Launcher, avec des groupes qui comptent comme une seule slice.
- Les cases à cocher Screens et Slices disparaissent. Une composition qui s'en servait affiche toutes les slices jusqu'à ce qu'un preset soit choisi.
- Les décalages Z par famille restent dans le plugin ; un groupe a le sien.

### 1.7 — 2026-12-13
- Matière unifiée, la même dans tous les modes : Base Color au fini satiné (léger reflet d'un studio fixe autour de la scène, liseré clair sur les faces vues de biais, reflet large de la lumière ponctuelle). Material Preset, Specular, Glossiness, Fresnel, Metallic, Reflection et Iridescence disparaissent. Emissive, Emissive Color, Bounce et Spread restent propres à *Texture*.
- Le paramètre Color disparaît : Base Color le remplace dans tous les modes. Les compositions en *Color* ou *Chase* reprennent la Base Color (gris foncé par défaut).
- Gradient et Edges passent dans le groupe Material.
- Éclairage refait : une lumière principale fixe dans la scène (Key Angle, Key Height, Key Intensity, Key Color) et une ambiance (Ambient, Ambient Color) remplacent Global Illumination et Global Color. Chaque face, faces avant comprises, prend une teinte selon son orientation, et le volume se lit mieux. La lumière ponctuelle devient Point X, Y, Z, Point Intensity et Point Color.
- Animations de la lumière ponctuelle réduites à Orbit, Sweep, Pulse et Strobe.
- Depth Fade (Camera) : assombrit ce qui est loin de la caméra.
- Light Preset refait pour le nouvel éclairage : Neutral, Top, Warm & Cool, Beat Pulse. Le Move Preset Spin disparaît.
- Chase : Reach élargit la zone du layer qui déclenche les slices. Scatter (chaque slice bouge dans sa propre direction) et Invert (déplacées au repos, en place quand elles s'activent). Move Preset Assemble et Disassemble.

### 1.6 — 2026-12-08
- Sélection plus fiable : quand Resolume renvoie d'un coup des valeurs qu'il gardait (en revenant sur le layer), les écrans et familles cochés ne changent plus tout seuls. Les placements d'écran et les listes Move, Light et Material Preset non plus : un preset renvoyé ainsi n'est pas réappliqué.

### 1.4 — 2026-11-04
- Lumière : couleur de la lumière ponctuelle et de son reflet (Point Color), et couleur de l'éclairage de base (Global Color).

### 1.3 — 2026-11-02
- Total Rot et Total Size tournent et agrandissent l'ensemble autour de son centre (slices avec leur décalage Z et leur extrusion, backdrops visibles), et non plus autour de l'origine de la scène.

### 1.2 — 2026-11-02
- Mode Texture : effet verre, avec le reflet de la lumière ponctuelle (Specular, Glossiness) et des faces qui deviennent réfléchissantes vues de biais (Fresnel).
- Slices transparentes dessinées du plus loin au plus proche : elles ne cachent plus celles qui sont derrière.

### 1.1 — 2026-11-02
- Mode Texture : matière Base Color pour les slices, layer émissif par-dessus (Emissive, Emissive Color), et lueur qui éclaire la matière autour d'elle (Bounce, Spread).
- Familles de slices choisies par écran, et décalage en Z par famille.

### 1.0 — 2026-10-28
- Première version : écrans de l'Advanced Output placés en 3D, slices et polygons à leur position de sortie, modes Texture / Color / Chase, caméra en orbite fixe autour de l'origine, extrusion des slices, sélection des écrans et familles comme SliceChase.
