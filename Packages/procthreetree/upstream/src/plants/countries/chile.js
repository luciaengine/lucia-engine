import { canopy, plant } from './recipe.js'
import { crown } from '../regions.js'
import { simple } from '../profiles.js'

// Mature forest forms. Leaf dimensions follow the same canopy-card scale
// as other country presets. The blade width is relative to its length.
const habitat = 'Temperate rainforest'
// prettier-ignore
export const chile = [
  plant(1441, 'Coigüe', 'Nothofagus nitida', habitat,
    'temperate rainforest coastal mountain', 'evergreen tall alternate glossy serrated',
    'Look for ascending limbs and short, glossy leaves with an uneven base, a long point and four to six pairs of veins.',
    canopy('Broadleaf',[23.8,.573,.309,.299,.573,28,9,.119,.412,.175],
      ['oval',.13,1.59,'#274c32','#91b95b'],
      ['lenticel','#635c53',.89,1.32,.246],
      {...crown(.989,[.816,1,.956,.642,.168],.047,.926),lowerDrop:.32},
      {...simple(.361,'rhombic',5,15,.025),petiole:.088,flush:[.62,.254,.172]},
      {arrangement:'alternate',margin:'serrate',toothDepth:.069,asymmetry:.05,
        leafCup:.084,leafTwist:.095,leafSpacing:.91,grooveDepth:.62,flare:1.21,irregularity:.76})),
  plant(1442, 'Ulmo', 'Eucryphia cordifolia', habitat,
    'temperate rainforest forest', 'evergreen flowering white opposite glossy',
    'Check the narrow crown, paired oblong leaves with a shallow heart-shaped base and solitary four-petalled white flowers with a ring of stamens.',
    canopy('Flowering',[17.6,.349,.26,.254,.537,25,8,.104,.314,.217],
      ['bloom',.17,1.39,'#3c6d3c','#fffdf6'],
      ['furrowed','#84705f',.61,1.05,.237],
      crown(.971,[.81,1,.957,.721,.2],.031,.767),
      {...simple(.309,'oblong',10,14,.032),petiole:.087,axillary:'ulmo'},
      {arrangement:'opposite',basalNotch:.088,margin:'serrate',toothDepth:.034,
        leafFold:.062,leafCurl:.041,underside:'#d5d1b7',undersideMix:.52,
        organDensity:.19,organSize:1.045,grooveDepth:.43,flare:1.03})),
  plant(1443, 'Tepa', 'Laureliopsis philippiana', habitat,
    'temperate rainforest wet forest', 'evergreen drooping opposite serrated aromatic',
    'Follow the heavy descending lower limbs and hanging sprays of opposite, finely toothed leaves against a straight ash-grey trunk.',
    canopy('Broadleaf',[16.2,.404,.258,.337,.401,26,9,.139,.49,.646],
      ['lance',.18,1.49,'#274d39','#8cab5e'],
      ['smooth','#99988f',.424,1.23,.314],
      {...crown(.947,[.864,.97,.998,.789,.244],.056,.7),lowerDrop:1.079},
      {...simple(.224,'oblong',9,19,.048),petiole:.115},
      {arrangement:'opposite',margin:'serrate',toothDepth:.058,taper:-.138,
        leafTwist:.149,leafCurl:.145,leafFold:.117,grooveDepth:.368,flare:1.124,irregularity:1.049})),
]

const photo = (slug, note) => [
  'Trees and Shrubs Online',
  'https://www.treesandshrubsonline.org/articles/' + slug.split('-')[0] + '/' + slug + '/',
  note,
]
export const chilePhotos = {
  'Patagonian Cypress': photo(
    'fitzroya-cupressoides',
    'Compare the tall narrow crown, hanging scale sprays and reddish, vertically split bark.',
  ),
  'Winter’s Bark': photo(
    'drimys-winteri',
    'Look for leathery, smooth-edged blades that broaden towards the tip.',
  ),
  'Chilean Hazelnut': photo(
    'gevuina-avellana',
    'Compare the spreading crown and glossy compound leaves with paired leaflets and a terminal leaflet.',
  ),
  ...Object.fromEntries(
    chile.map(({ name, latin, note }) => [name, photo(latin.toLowerCase().replace(' ', '-'), note)]),
  ),
}
