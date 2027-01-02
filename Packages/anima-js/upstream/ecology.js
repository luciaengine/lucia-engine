import { animalSpecies, regionalAnimalKeys } from './animals.js'

// Deliberately small, editable art-direction presets for Central Europe.
// Evaluate when a tile or its weather changes, never once per animal draw.
export const biomes=Object.freeze({
  meadow:'Meadow',garden:'Garden',hedgerow:'Hedgerow',farmland:'Farmland',
  woodland:'Woodland',pond:'Pond margin',river:'Riverbank',town:'Town',alpine:'Alpine slopes',sea:'Coastal waters',
})
const locations={}
const garden='garden hedgerow woodland town'
const bloom='meadow garden hedgerow farmland'
const edge='hedgerow woodland garden'
const banks='pond river'
const fields='farmland meadow hedgerow'
const patch=(keys,places,layer,cycle='day',start=1,end=12)=>{
  const biomes=Object.freeze(places.split(' '))
  for(const key of keys.split(' ')) locations[key]=Object.freeze({biomes,layer,cycle,start,end})
}
patch('dragonfly damselfly',banks,'shore','sun',5,9)
patch('pond-skater',banks,'water','day',3,10)
patch('hoverfly bumblebee honeybee',bloom,'flowers','sun',3,10)
patch('hawk-moth',bloom+' town','flowers','sun',4,10)
patch('red-mason-bee',bloom,'flowers','sun',3,6)
patch('ladybird',bloom,'grass','sun',3,10)
patch('earwig common-earwig',edge+' farmland','litter','night',4,10)
patch('house-fly','town garden farmland','ground','day',4,10)
patch('cockroach','town','buildings','night')
patch('peacock small-tortoiseshell brimstone comma',bloom+' woodland','flowers','sun',3,10)
patch('small-white red-admiral',bloom,'flowers','sun',4,10)
patch('orange-tip','meadow hedgerow garden woodland','flowers','sun',3,6)
patch('common-blue old-world-swallowtail marbled-white meadow-brown',bloom,'flowers','sun',5,9)
patch('speckled-wood','woodland hedgerow garden','flowers','sun',4,9)
patch('rose-chafer','garden meadow hedgerow woodland','flowers','sun',5,9)
patch('european-stag','woodland hedgerow garden','wood','dusk',5,8)
patch('firebug garden-ant','garden hedgerow meadow woodland town','ground','day',3,10)
patch('european-hornet','woodland garden hedgerow','canopy','day',4,10)
patch('great-green',fields+' garden','grass','day',6,10)
patch('glow-worm','meadow hedgerow woodland garden','grass','glow',6,7)
patch('lesser-glow-worm','woodland hedgerow meadow garden','air','glow',6,7)
patch('earthworm','garden meadow woodland hedgerow farmland pond river','soil','damp',3,11)
patch('european-mole','meadow garden farmland woodland hedgerow','soil','any')
patch('common-vole',fields,'grass','any')
patch('common-shrew','hedgerow woodland garden meadow pond','litter','any')
patch('edible-dormouse','woodland garden hedgerow','canopy','night',5,10)
patch('common-frog','pond river woodland garden meadow hedgerow','shore','frog',3,10)
patch('tree-frog','pond river hedgerow meadow','shrubs','frog',4,9)
patch('marsh-frog',banks,'shore','frog',4,10)
patch('fire-salamander','woodland river','litter','damp',3,10)
patch('alpine-salamander','alpine','ground','damp',5,9)
patch('wood-mouse','woodland garden hedgerow town farmland meadow','litter','night')
patch('roman-snail','garden hedgerow woodland meadow','litter','damp',4,10)
patch('red-slug','garden hedgerow woodland river pond meadow','litter','damp',3,11)
patch('common-mosquito','pond river garden woodland hedgerow town meadow','air','crepuscular',4,10)
patch('common-midge',banks+' garden meadow farmland','air','swarm',3,10)
patch('common-pipistrelle','town garden woodland hedgerow pond river meadow farmland','air','night',4,10)
patch('roach stickleback',banks,'water','any')
patch('brown-trout','river','water','any')
patch('european-eel','river sea','water','night')
patch('atlantic-herring atlantic-mackerel atlantic-cod european-sea-bass common-stingray moon-jellyfish harbour-seal','sea','water','any')
patch('shore-crab common-starfish','sea','ground','any')
patch('domestic-cat','town garden hedgerow meadow farmland','ground','any')
patch('red-fox','woodland hedgerow farmland meadow garden town','ground','any')
patch('red-squirrel','woodland garden town hedgerow','canopy','day')
patch('hedgehog','garden hedgerow meadow woodland town','litter','night',4,10)
patch('brown-hare','farmland meadow hedgerow','grass','any')
patch('wild-rabbit','garden meadow farmland hedgerow town','grass','any')
patch('leveret',fields,'grass','any',2,10)
patch('rabbit-kit',bloom+' town','grass','any',3,10)
patch('mountain-hare','alpine woodland','grass','any')
patch('alpine-marmot','alpine','ground','day',4,10)
patch('european-hamster european-ground-squirrel','farmland meadow hedgerow','grass','day',4,10)
patch('badger polecat','woodland hedgerow garden farmland meadow river','litter','night')
patch('pine-marten','woodland hedgerow','canopy','night')
patch('stone-marten','garden hedgerow woodland town farmland','ground','night')
patch('stoat least-weasel','woodland hedgerow meadow farmland garden river alpine','grass','any')
patch('otter','river pond','shore','any')
patch('eurasian-beaver coypu muskrat','river pond','shore','any')
patch('water-vole','river pond meadow','shore','any')
const clearings='woodland meadow hedgerow farmland'
patch('red-deer red-hind roe-deer roe-doe fallow-deer fallow-doe sika-deer',clearings,'ground','any')
patch('red-deer-calf roe-fawn',clearings,'grass','any',5,10)
patch('wild-boar wild-sow',clearings+' river','ground','any')
patch('boar-piglet',clearings+' river','ground','any',2,11)
patch('chamois alpine-ibex','alpine','ground','day')
patch('mouflon','alpine woodland meadow','ground','day')
patch('european-bison','woodland meadow','ground','any')
patch('eurasian-elk','woodland meadow river pond','ground','any')
patch('reindeer','woodland alpine','ground','any')
patch('wolf',clearings+' alpine','ground','any')
patch('lynx brown-bear','woodland meadow alpine','ground','any')
patch('wildcat','woodland meadow hedgerow','ground','night')
patch('raccoon','river pond garden woodland town','ground','night')
patch('raccoon-dog golden-jackal',clearings+' river pond','ground','night')
patch('pheasant-hen grey-partridge',fields+' woodland','grass')
patch('common-quail',fields,'grass','day',4,10)
patch('capercaillie hazel-grouse','woodland alpine','ground')
patch('black-grouse','woodland meadow alpine','ground')
patch('rock-ptarmigan','alpine','ground')
patch('sand-lizard','meadow hedgerow garden farmland','ground','sun',4,9)
patch('wall-lizard','town hedgerow garden farmland','ground','sun',3,10)
patch('slow-worm','meadow garden hedgerow woodland','litter','any',4,9)
patch('grass-snake','pond river meadow hedgerow woodland','shore','day',4,9)
patch('smooth-snake','meadow hedgerow woodland farmland','ground','sun',4,9)
patch('adder','meadow hedgerow woodland alpine','ground','sun',4,9)
patch('blackbird',garden+' meadow','shrubs')
patch('robin blue-tit great-tit wren chaffinch',garden,'shrubs')
patch('house-sparrow','town farmland garden hedgerow','buildings')
patch('goldfinch',bloom+' town','shrubs')
patch('yellowhammer linnet tree-sparrow pheasant',fields,'grass')
patch('skylark','meadow farmland','grass')
patch('white-wagtail','river pond meadow farmland town','ground')
patch('starling',bloom+' town','canopy')
patch('barn-swallow','farmland meadow pond river town','air','day',4,9)
patch('great-spotted-woodpecker green-woodpecker nuthatch',edge,'wood')
patch('jay song-thrush bullfinch',edge,'canopy')
patch('wood-pigeon','woodland farmland town garden hedgerow','canopy')
patch('cuckoo','woodland hedgerow pond meadow','canopy','day',4,8)
patch('feral-pigeon','town','buildings')
patch('collared-dove magpie carrion-crow','town garden farmland meadow hedgerow','canopy')
patch('house-martin swift','town farmland river pond','air','day',4,9)
patch('jackdaw black-redstart','town farmland alpine','buildings')
patch('buzzard red-kite kestrel',fields+' town','air')
patch('peregrine','town alpine river farmland','air')
patch('sparrowhawk',garden,'air')
patch('tawny-owl',garden,'canopy','night')
patch('barn-owl',fields+' town','air','night')
patch('eagle-owl','woodland alpine river','canopy','night')
patch('white-stork','meadow farmland pond river','shore','day',3,9)
patch('crane','pond river farmland meadow','shore')
patch('grey-heron great-egret kingfisher',banks,'shore')
patch('black-headed-gull cormorant',banks,'air')
patch('common-tern',banks,'air','day',4,9)
patch('mallard mute-swan greylag-goose canada-goose coot moorhen great-crested-grebe tufted-duck',banks,'water','any')
// Keep domestic stock on the farm unless the host explicitly places it.
patch('horse grey-horse draft-horse pony foal donkey cow simmental-cow highland-cow bull calf water-buffalo','farmland','ground','any')
patch('sheep ram lamb goat billy-goat goat-kid alpaca llama pig saddleback-pig piglet','farmland','ground','any')
patch('domestic-rabbit lop-rabbit','farmland garden','grass','any')
patch('border-collie shepherd-dog dachshund kitten persian-cat persian-kitten norwegian-forest-cat norwegian-forest-kitten siamese-cat siamese-kitten','farmland garden town','ground','any')
patch('rooster hen chick guinea-fowl turkey','farmland','ground')
patch('domestic-duck domestic-goose','pond farmland','water')
patch('haflinger friesian mule donkey-foal pony-foal','farmland','ground','any')
patch('brown-swiss angus galloway limousin jersey simmental-calf highland-calf buffalo-calf','farmland','ground','any')
patch('heath-sheep merino blackhead-sheep shorn-sheep pygmy-goat boer-goat alpine-goat','farmland','ground','any')
patch('mangalica vietnamese-pig miniature-pig alpaca-cria llama-cria','farmland','ground','any')
patch('runner-duck muscovy-duck domestic-drake duckling gosling','pond farmland','water')
patch('turkey-hen turkey-poult guinea-keet domestic-quail indian-peacock peahen','farmland garden','ground')
patch('domestic-pigeon','farmland garden town','buildings')
patch('german-giant dwarf-rabbit domestic-rabbit-kit guinea-pig','farmland garden','grass','any')
patch('house-mouse brown-rat black-rat','town farmland garden','ground','night')
patch('bernese-mountain-dog farm-dog farm-terrier labrador puppy black-cat white-cat calico-cat','farmland garden town','ground','any')
patch('airedale-terrier chow-chow pomeranian','farmland garden town','ground','any')
export const habitatRules=Object.freeze(locations)

const seasonMonths={spring:5,summer:7,autumn:9,winter:1}
function readSite(site) {
  const {biome,range='europe',hour=14,season='summer',weather='sun',sunrise=6,sunset=19}=site
  const month=site.month??seasonMonths[season]
  if(range!=='europe'&&range!=='central')throw new RangeError('Expected europe or central as the animal range')
  if(!Object.hasOwn(biomes,biome)||!['sun','cloud','rain'].includes(weather)||
    !Number.isInteger(month)||month<1||month>12||!Number.isFinite(hour)||hour<0||hour>=24||
    !(sunrise>=0&&sunrise<sunset&&sunset<=24)||!Number.isFinite(sunrise+sunset))
    throw new RangeError('Expected a biome, local hour, weather and season or month')
  const nearWater=site.nearWater??(biome==='pond'||biome==='river'||biome==='sea')
  const wet=site.moisture??(weather==='rain'?0.94:nearWater?0.79:weather==='cloud'?0.51:0.28)
  const cover=site.cover??(biome==='woodland'||biome==='hedgerow'?0.85:0.33)
  if(!(wet>=0&&wet<=1&&cover>=0&&cover<=1&&Number.isFinite(wet+cover)))
    throw new RangeError('Moisture and cover must be between zero and one')
  return {biome,range,month,nearWater,wet,cover,rain:weather==='rain',bright:weather==='sun',
    afterRain:!!site.afterRain,twilight:hour>=sunset-1.6||hour<sunrise+1.6,
    night:hour>=sunset||hour<sunrise,dusk:hour>=sunset-1&&hour<sunset+3,
    flowers:site.flowers!==false,lit:!!site.artificialLight}
}

function inactive(key,rule,s) {
  if(!rule) return 'Outside the regional collection'
  if(s.range==='central'&&key==='reindeer') return 'Outside Central Europe'
  if(!rule.biomes.includes(s.biome)) return 'Different biome'
  if(s.month<rule.start||s.month>rule.end) return 'Out of season'
  if((rule.layer==='water'||s.biome==='sea'||rule.layer==='shore'&&['river','pond'].includes(s.biome)||
    ['dragonfly','damselfly','tree-frog','marsh-frog','water-vole'].includes(key))&&!s.nearWater) return 'Needs nearby water'
  if(rule.layer==='flowers'&&!s.flowers) return 'No flowers available'
  switch(rule.cycle) {
    case 'day':
    case 'sun':
      if(s.night) return 'Active by day'
      if(s.rain&&(rule.cycle==='sun'||key==='kestrel')) return 'Sheltering from rain'
      break
    case 'night':
      if(!s.night) return 'Active after sunset'
      break
    case 'crepuscular':
      if(!s.twilight) return 'Waiting for dusk or dawn'
      if(s.rain) return 'Sheltering from rain'
      break
    case 'swarm':
      if(!s.nearWater) return 'Needs nearby water'
      if(s.rain) return 'Sheltering from rain'
      break
    case 'dusk':
      if(!s.dusk) return 'Active around dusk'
      if(s.rain) return 'Sheltering from rain'
      break
    case 'glow':
      if(!s.night) return 'Waiting for sunset'
      if(s.lit) return 'Too much artificial light'
      if(s.rain) return 'Sheltering from rain'
      break
    case 'frog':
      if(!s.nearWater&&s.wet<0.63&&!s.rain) return 'Needs damp ground'
      if(!s.nearWater&&s.bright&&!s.night&&s.cover<0.56) return 'Needs shade or water'
      break
    case 'damp':
      if(s.afterRain&&s.wet>=0.62) break
      if(!s.rain&&s.wet<0.62) return 'Waiting for damp soil'
      if(!s.rain&&!s.night&&s.bright&&s.cover<0.72) return 'Waiting for shade'
      break
  }
  return null
}

/** Use before loading a pack. No model or renderer is needed. */
export function animalActivity(key,site) {
  if(!Object.hasOwn(animalSpecies,key)) throw new RangeError('Unknown animal')
  const rule=habitatRules[key]
  const reason=inactive(key,rule,readSite(site))
  return {active:reason===null,reason,layer:rule?.layer??null}
}

export function selectAnimals(site) {
  const sample=readSite(site)
  return regionalAnimalKeys.filter(key=>!inactive(key,habitatRules[key],sample))
}
