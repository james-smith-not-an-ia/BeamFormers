// What the page says, in English as the engine names things, and in French.
const french = {
  // groups
  'Probe': 'Sonde', 'Transmit': 'Émission', 'Medium': 'Milieu', 'Phantom': 'Fantôme', 'Obstacles': 'Obstacles', 'Echo simulator': 'Simulateur d’écho',
  'Beamformer': 'Formation de voies', 'Display': 'Affichage',
  // settings
  'Geometry': 'Géométrie', 'Elements': 'Éléments', 'Elements per side': 'Éléments par côté', 'Centre frequency': 'Fréquence centrale', 'Bandwidth': 'Bande passante',
  'Pitch': 'Pas', 'Radius': 'Rayon', 'Aberrating layer': 'Couche aberratrice', 'Wave': 'Onde', 'Transmits': 'Tirs', 'Widest angle': 'Angle maximal',
  'Source behind': 'Source en arrière', 'Sound speed': 'Célérité', 'Attenuation': 'Atténuation', 'Noise': 'Bruit', 'Width': 'Largeur', 'Depth': 'Profondeur',
  'Tank walls': 'Parois de cuve', 'Wall echo': 'Écho des parois', 'Scatterers': 'Diffuseurs', 'Contrast': 'Contraste', 'Motion': 'Mouvement', 'Seed': 'Tirage',
  'Obstacle': 'Obstacle', 'Across': 'Latéral', 'Size': 'Taille', 'Opacity': 'Opacité', 'Surface echo': 'Écho de surface', 'Delay': 'Retard', 'Gain': 'Gain',
  'Answers': 'Réponses', 'Between answers': 'Entre les réponses', 'Apodization': 'Apodisation', 'F-number': 'Ouverture (F)', 'Sound speed error': 'Erreur de célérité',
  'Coherence exponent': 'Exposant de cohérence', 'Lags': 'Décalages', 'Points in depth': 'Points en profondeur', 'Voxels in depth': 'Voxels en profondeur',
  'Dynamic range': 'Dynamique', 'Depth gain': 'Gain en profondeur', 'Colours': 'Couleurs', 'Volume': 'Volume', 'Cut away': 'Écorché', 'Wavefronts': 'Fronts d’onde',
  'Channel data': 'Signaux des voies', 'Time scale': 'Échelle de temps',
  // choices
  'Linear': 'Linéaire', 'Convex': 'Convexe', 'Ring': 'Anneau', 'Matrix': 'Matrice', 'Spiral': 'Spirale', 'Plane': 'Plane', 'Diverging': 'Divergente',
  'One element': 'Un élément', 'Points': 'Points', 'Wires': 'Fils', 'Cysts': 'Kystes', 'Vessel': 'Vaisseau', 'Heart': 'Cœur', 'Bubbles': 'Bulles', 'None': 'Aucun',
  'Sphere': 'Sphère', 'Ribs': 'Côtes', 'Plate': 'Plaque', 'Boxcar': 'Rectangle', 'Translucent': 'Translucide', 'Brightest': 'Maximum',
  'Grey': 'Gris', 'Aurora': 'Aurore', 'Ember': 'Braise', 'Ice': 'Glace', 'Signal': 'Signal',
  // scenes
  'Plane waves': 'Ondes planes', 'A linear array, seven plane waves compounded, cysts in speckle': 'Une barrette linéaire, sept ondes planes combinées, des kystes dans le speckle',
  'Resolution': 'Résolution', 'Pairs of points closer and closer: what the aperture and the bandwidth separate': 'Des paires de points de plus en plus proches : ce que séparent l’ouverture et la bande passante',
  'Phased sector': 'Secteur phasé', 'A small array at half a wavelength, diverging waves, a wide sector': 'Une petite barrette à demi-longueur d’onde, des ondes divergentes, un large secteur',
  'A curved array and its fan, through ribs': 'Une barrette courbe et son éventail, à travers des côtes',
  'Elements all around the medium, each one transmits in turn': 'Des éléments tout autour du milieu, chacun émet à son tour',
  'Shadow': 'Ombre', 'A stone that stops the sound: its echo, and the shadow behind it': 'Un calcul qui arrête le son : son écho, et l’ombre derrière lui',
  'Aberration': 'Aberration', 'A layer that delays each element differently, and the coherence that tells': 'Une couche qui retarde chaque élément différemment, et la cohérence qui le révèle',
  'A transponder in a tank of water: each pulse comes back four times': 'Un transpondeur dans une cuve d’eau : chaque impulsion revient quatre fois',
  'A matrix of 144 elements forms a volume from diverging waves': 'Une matrice de 144 éléments forme un volume à partir d’ondes divergentes',
  'Sparse spiral': 'Spirale lacunaire', 'As many elements, on a spiral: a larger aperture and no grating lobe': 'Autant d’éléments, sur une spirale : une ouverture plus grande et pas de lobe de réseau',
  'Beating volume': 'Volume battant', 'A shell that beats, a volume formed again at each moment': 'Une coque qui bat, un volume reformé à chaque instant',
  'Bubbles rise in a tank, followed in the plane': 'Des bulles montent dans une cuve, suivies dans le plan',
  // the beamformers
  'Delay and sum: each element is delayed by the time of its echo, then all are summed. The reference.':
    'Retard et somme : chaque voie est retardée du temps de son écho, puis toutes sont sommées. La référence.',
  'Delay, multiply and sum: the products of every pair of elements. Narrower main lobe, lower side lobes.':
    'Retard, produit et somme : les produits de chaque paire de voies. Lobe principal plus fin, lobes secondaires plus bas.',
  'Coherence factor: the sum is weighted by how much of the energy adds up in phase.':
    'Facteur de cohérence : la somme est pondérée par la part de l’énergie qui s’additionne en phase.',
  'Phase coherence factor: weighted by how much the phases of the elements agree, whatever their amplitudes.':
    'Facteur de cohérence de phase : pondération par l’accord des phases entre voies, quelles que soient les amplitudes.',
  'Short-lag spatial coherence: the image is the correlation between neighbouring elements, not the amplitude.':
    'Cohérence spatiale à courts décalages : l’image est la corrélation entre voies voisines, non l’amplitude.',
  // the engine
  'Echoes': 'Échos', 'Draft': 'Ébauche', 'Image': 'Image', 'View': 'Vue', 'Channels': 'Voies', 'Samples': 'Échantillons', 'Grid': 'Grille',
  'Wavelength': 'Longueur d’onde', 'Delays': 'Retards', 'Frames': 'Images', 'software rendering': 'rendu logiciel',
  // tools
  'Whole view': 'Vue d’ensemble', 'Save a picture': 'Enregistrer une image', 'Hide the interface': 'Masquer l’interface', 'Full screen': 'Plein écran', 'Help': 'Aide',
  'Change language': 'Changer de langue', 'Play': 'Lecture', 'Pause': 'Pause', 'Picture saved:': 'Image enregistrée :',
  'Drag': 'Glisser', 'move the plane, or turn the volume': 'déplacer le plan, ou tourner le volume', 'Wheel': 'Molette', 'zoom on the pointer': 'zoomer sur le pointeur',
  'Double click on a slider': 'Double clic sur un curseur', 'back to its value in the scene': 'retour à sa valeur dans la scène', 'Space': 'Espace', 'play or pause what moves': 'lire ou suspendre ce qui bouge',
  'next beamformer': 'formation de voies suivante', 'whole view, picture, hide, full screen': 'vue d’ensemble, image, masquer, plein écran', 'next or previous scene': 'scène suivante ou précédente',
  'Echoes are simulated and images formed on the graphics device, from ideal wavefronts and single scattering.':
    'Les échos sont simulés et les images formées sur le processeur graphique, à partir de fronts d’onde idéaux et de diffusion simple.',
};

let tongue = localStorage.getItem('beamformers.language') ?? (navigator.language?.startsWith('fr') ? 'fr' : 'en');
document.documentElement.lang = tongue;

export const current = () => tongue;
export const t = text => (tongue === 'fr' && french[text]) || text;
export function change() {
  tongue = tongue === 'fr' ? 'en' : 'fr';
  localStorage.setItem('beamformers.language', tongue);
  document.documentElement.lang = tongue;
}
