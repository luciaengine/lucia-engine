import {Color} from 'three'
import {unit} from './seed.js'

// Authored sRGB swatches in upper, lower, transmitted order. Thickness
// is a design choice in micrometres. Winter has no leaf surface to draw.
const table={
  linden:{microns:190,
    spring:[0x799439,0x90a958,0x697510],summer:[0x445b21,0x536835,0x394609],autumn:[0xa67a27,0xb78d42,0x6e590b]},
  horseChestnut:{microns:240,
    spring:[0x709342,0x86a55f,0x59690e],summer:[0x425929,0x526940,0x33410f],autumn:[0xa37228,0xb38945,0x69530e]},
  plane:{microns:210,
    spring:[0x788e3f,0x8ca45e,0x626e0c],summer:[0x506829,0x60753f,0x46540c],autumn:[0xa8782d,0xb68b4c,0x755d11]},
  oak:{microns:290,summerProjection:.74,reliefTint:Object.freeze([1.13,1.08,.56]),
    spring:[0x788d39,0x8da358,0x4d570c],summer:[0x485d20,0x596c35,0x39450a],autumn:[0xa9732b,0xb58a45,0x5b470c]},
  birch:{microns:130,
    spring:[0x7b923c,0x8ca460,0x6f7c11],summer:[0x425720,0x536638,0x45500b],autumn:[0xaa8421,0xb99440,0x806e08]},
  beech:{microns:155,
    spring:[0x72903e,0x88a65b,0x687818],summer:[0x49612e,0x5b7044,0x424f12],autumn:[0xac762d,0xbc8b50,0x775c12]}
}

// Linear RGB for thin tissue. Thickness is the fraction lost in a thicker
// blade, folded into the colour once, before a batch reaches the renderer.
// The seasonal tree swatches above already include this loss.
function profile(names,r,g,b,thickness){
  const rgb=Object.freeze([r,g,b].map(c=>c*(1-thickness)))
  const entry=Object.freeze({rgb,thickness})
  for(const name of names.split(' '))table[name]=entry
}
profile('broad apple pear cherry alder poplar hornbeam hornbeamHedge hazel',.105,.163,.012,.16)
profile('willow',.117,.181,.009,.08)
profile('shrub blackthorn bramble wildRose azalea laburnum treePeony chinaRose hydrangea broom',.106,.158,.012,.24)
profile('box boxHedge rhododendron laurel oleander citrus camellia myrtle magnolia',.092,.147,.011,.68)
profile('needle conifer umbrellaPine pine fir spruce larch cypress yewHedge tuft furze heath',.079,.138,.014,.966)
profile('thick agave yucca dracaena cabbageTree stonecrop seaCactus',.085,.137,.016,.95)
profile('climber ivy bostonIvy virginiaCreeper clematis honeysuckle climbingRose',.097,.151,.012,.32)
profile('vineyard houseVine stakeVine hops',.122,.182,.014,.17)
profile('grass meadow painterly lawn hay sedge blueFescue variegatedSedge turtleGrass',.131,.196,.016,.09)
profile('crop maize wheat rye barley spelt einkorn emmer millet foxtailMillet oats triticale sorghum',.115,.172,.013,.21)
profile('fieldBean pea lentil lupin alfalfa sainfoin vetch crimsonClover soybean bean redClover whiteClover',.106,.18,.012,.16)
profile('flax buckwheat tobacco hemp mustard phacelia woad madder weld fullersTeasel charlock rapeseed',.103,.164,.013,.24)
profile('onion leek garlic chives wildGarlic grapeHyacinth asparagus',.097,.151,.014,.39)
profile('beet turnip swede fodderBeet radish gardenRadish oilRadish beetroot skirret parsnip salsify horseradish carrot',.096,.154,.013,.22)
profile('tomato bellPepper cucumber pumpkin potato sunflower jerusalemArtichoke rhubarb artichoke butterbur',.09,.157,.012,.25)
profile('dill parsley lovage chervil caraway coriander wildCarrot yarrow',.112,.172,.012,.12)
profile('gooseberry blueberry raspberry fig strawberry redCurrant shrubRose',.097,.158,.013,.22)
profile('greatBurnet brownKnapweed nettle sage meadowsweet purpleLoosestrife marshMarigold plantain dandelion',.11,.168,.012,.18)
profile('teasel thistle chicory bugloss mullein dock burdock lavender',.093,.155,.014,.31)
profile('flower wildflowers poppy cornflower chamomile hollyhock corncockle oxeyeDaisy daisy woodAnemone calendula dahlia',.111,.176,.014,.18)
profile('trailingPelargonium uprightGeranium nasturtium threadleafCoreopsis petunia potChrysanthemum',.104,.169,.015,.24)
// After thickness loss these round to the measured lettuce bands.
profile('lettuce',.044,.103,.025,.12)
profile('endive cornSalad spinach chard orache sorrel goodKingHenry',.09,.178,.018,.12)
profile('cabbage kale kohlrabi savoy cauliflower brusselsSprouts',.095,.148,.014,.43)
profile('fern woodFern wallFern ostrichFern fiddlehead royalFern bracken hartsTongue',.102,.177,.011,.11)
profile('water reeds rush cattail giantHorsetail yellowIris arrowhead floweringRush',.095,.162,.015,.29)
profile('whiteWaterLily yellowPondLily frogbit',.104,.15,.014,.74)
profile('pondweed duckweed waterCrowfoot seaFeather scrollAlga antlerAlga',.078,.163,.018,.12)
profile('blueFork',.038,.106,.074,.21)
profile('moss cushionMoss featherMoss starMoss',.103,.162,.015,.52)
profile('lichen goldenLichen silverLichen reindeerLichen',.118,.127,.067,.89)
profile('petal',.49,.43,.365,.06)
profile('autumn redCabbage redOgo coralWeed reefRose',.193,.061,.012,.18)
profile('dry dryStems stubble windrow',.152,.092,.032,.64)
profile('wood cushionSponge seaAnemone seaFan tableCoral brainCoral seaStar seaCucumber',0,0,0,1)

for(const p of Object.values(table)){
  if(p.rgb)continue
  for(const season of ['spring','summer','autumn'])Object.freeze(p[season])
  Object.freeze(p)
}
export const leafOptics=Object.freeze(table)

// Organ numbers belong to a template. In particular 2 can be a green
// head, a vine leaf or a woody shoot. Only maize has green husks at 6.
export function plantLayout(species){
  if(species==='vineyard')return 'vine'
  if(species==='houseVine'||table[species]===table.climber)return 'climber'
  if(species==='maize')return 'maize'
  return 'plant'
}

// A per-geometry label survives LOD assembly without a vertex stream.
export function treeOptics(tree,species,tissue=false,season){
  tree.leaves.userData.species=species
  if(tissue)tree.leaves.userData.tissue=true
  if(typeof season==='string')tree.leaves.userData.season=season
  return tree
}

export function leafTransmittance(species='broad',translucency=1,season='summer'){
  unit(translucency,'translucency')
  const profile=Object.hasOwn(table,species)?table[species]:table.broad
  if(profile.microns&&season==='winter')return [0,0,0]
  if(profile.rgb&&profile!==table.petal&&season==='autumn')return table.autumn.rgb.map(c=>c*(1-profile.thickness)*translucency)
  const rgb=profile.rgb??new Color((profile[season]??profile.summer)[2]).toArray()
  return rgb.map(c=>c*translucency)
}
