import {animalSpecies} from './animals.js'

// The otter handles larger prey with both paws before swallowing.
export const otterMealSeconds=3.08

// From the last hind push to the muzzle entering the snow (23.976 fps).
export const foxFlight=.488

// The wildlife scheduler and the joint solver share one clock. The
// scheduler can let a half-completed descent finish before dawn motion.
const bovineRest={downTime:4.56,upTime:4.48,pace:1}
const goatRest={downTime:4.473,upTime:2.273,pace:1}
const camelRest={downTime:3.349,upTime:2.803,pace:1}
const pigRest={downTime:4.614,upTime:3.2032,pace:1}
const deerRest={downTime:3.733,upTime:2.42,pace:1}
const horseRest={downTime:3.33,upTime:2.6,pace:1}
export const pastureRest={
  'red-deer':deerRest,'roe-deer':deerRest,'fallow-deer':deerRest,
  'sika-deer':deerRest,'eurasian-elk':deerRest,reindeer:deerRest,
  horse:horseRest,pony:horseRest,mule:horseRest,donkey:horseRest,
  pig:pigRest,'wild-boar':pigRest,
  bull:bovineRest,'water-buffalo':bovineRest,'billy-goat':goatRest,
  ram:{...goatRest,pace:1.074},alpaca:camelRest,llama:camelRest
}
export const felineSleep={downTime:4.985,upTime:4.2}
export const canineSleep={downTime:1.415,upTime:1.361}
export function sleepCycle(key,family){
  return pastureRest[family??key]??(felineKey(key)?felineSleep:canidKey(key)?canineSleep:null)
}
export function restTempo(clip,juvenile){
  if(clip.pace==null)return 1
  return clip.pace*(juvenile?.839:1)
}

// Growth uses the actual proportions of both rigs. Columns are the juvenile
// multiplier at birth and handover, then juvenile / adult standing hip height
// and body length, first for females and optionally for males. Exclude antlers,
// plumes and trailing tails. These constants also work in a headless world.
const growth={
  'red-deer-calf':          [.74,1.29,.616,.52,.528,.426],
  'roe-fawn':               [.74,1.28,.625,.576,.604,.551],
  'boar-piglet':            [.62,1.55,.452,.428,.398,.35],
  leveret:                  [.56,1.45,.46,.484],
  'rabbit-kit':             [.54,1.14,.764,.699],
  foal:                     [.85,1.22,.743,.535],
  calf:                     [.79,1.27,.587,.473,.622,.447],
  lamb:                     [.7,1.3,.61,.545,.531,.456],
  'goat-kid':               [.73,1.38,.53,.446,.479,.364],
  piglet:                   [.63,1.7,.376,.317],
  kitten:                   [.6,1.36,.525,.591],
  'persian-kitten':         [.6,1.32,.579,.615],
  'norwegian-forest-kitten':[.6,1.39,.532,.56],
  'siamese-kitten':         [.6,1.38,.536,.578],
  chick:                    [.65,1.82,.316,.367,.212,.219],
  duckling:                 [.64,1.81,.348,.328,.309,.291],
  gosling:                  [.68,1.93,.328,.267],
  'guinea-keet':            [.72,1.84,.267,.304],
  'turkey-poult':           [.71,1.97,.29,.274,.197,.202],
  'domestic-rabbit-kit':    [.65,1.35,.61,.582],
  puppy:                    [.67,1.4,.626,.674],
  'donkey-foal':            [.8,1.27,.676,.478],
  'pony-foal':              [.78,1.26,.704,.479],
  'simmental-calf':         [.79,1.27,.616,.466,.613,.422],
  'highland-calf':          [.76,1.28,.668,.464,.508,.376],
  'buffalo-calf':           [.79,1.27,.667,.47],
  'alpaca-cria':            [.76,1.28,.647,.542],
  'llama-cria':             [.76,1.28,.616,.528],
}
// A single juvenile mesh can lead to different adult silhouettes. Store
// its relative height and nose-to-dock length for each alternate adult.
// Keep the young smaller than the parent, including miniature breeds.
const alternate={
  'grey-horse':[.749,.543],'draft-horse':[.765,.477],haflinger:[.865,.582],friesian:[.745,.511],
  'brown-swiss':[.623,.516],angus:[.725,.526],galloway:[.784,.55],limousin:[.64,.502],jersey:[.729,.621],
  'heath-sheep':[.637,.625],merino:[.6,.51],'blackhead-sheep':[.543,.468],'shorn-sheep':[.584,.553],
  'pygmy-goat':[.948,.696],'boer-goat':[.558,.401],'alpine-goat':[.492,.433],
  'saddleback-pig':[.364,.306],mangalica:[.432,.346],'vietnamese-pig':[.795,.544],'miniature-pig':[.807,.692],
  'lop-rabbit':[.583,.562],'dwarf-rabbit':[.811,.793],'german-giant':[.326,.316],
  'black-cat':[.624,.674],'white-cat':[.6,.656],'calico-cat':[.582,.634],
  'bernese-mountain-dog':[.419,.422],'farm-terrier':[.896,.884],labrador:[.495,.506],
  'airedale-terrier':[.53,.634],'chow-chow':[.68,.741],pomeranian:[1.251,1.404],
  'border-collie':[.621,.636],'shepherd-dog':[.509,.502],dachshund:[1.71,.96],
  'runner-duck':[.258,.423]
}
const ease=t=>t<=0?0:t>=1?1:t*t*(3-2*t)
export function grow(a,p) {
  // Preserve the logical life-stage scale. Measure the rendered body, its
  // stride and the social clearance in the units of the current model.
  a.scale=.54+.46*Math.min(1,a.age)
  const row=growth[a.grewFrom??a.key]
  if(!row||!p.juvenile&&!a.grewFrom) {
    a.rigScale=a.rigLength=a.scale
    return
  }
  const i=a.sex==='m'&&row.length===6?4:2
  const variant=alternate[a.adultKey]
  const y=variant?.[0]??row[i],x=variant?.[1]??row[i+1]
  const end=variant?Math.min(.94/y,Math.max(row[1],.71/y)):row[1]
  // Foals grow into their long legs. Divide the change in aspect between
  // the two rigs instead of doubling the barrel length in a single frame.
  const aspect=Math.sqrt(y/x)
  if(!a.grewFrom) {
    const birth=variant?Math.min(row[0],.47/y):row[0]
    a.rigScale=birth+(end-birth)*ease(a.age)
    a.rigLength=a.rigScale*(1+(aspect-1)*ease((a.age-.32)/.68))
  } else {
    const remaining=1-ease((a.age-1)/.47)
    a.rigScale=1+(end*y-1)*remaining
    a.rigLength=1+(end*aspect*x-1)*remaining
    if(!remaining)a.grewFrom=null
  }
}

// Seconds per walk cycle, walk distance and gallop distance (metres).
// Authoring and the asset-free simulation use the same calibration.
export const hoofMeasures={
  'red-deer':         [1.41,1.2,2.96],
  'red-hind':         [1.23,1.13,2.77],
  'red-deer-calf':    [1.086,.679,1.81],
  'roe-deer':         [1.02,.827,2.59],
  'roe-doe':          [.973,.793,2.44],
  'roe-fawn':         [.993,.486,1.47],
  'fallow-deer':      [1.07,1.022,2.76],
  'fallow-doe':       [1.04,.875,2.31],
  'sika-deer':        [1.13,.895,2.52],
  chamois:            [1.13,.701,2.29],
  'alpine-ibex':      [1.331,.77,2.52],
  mouflon:            [1.104,.773,2.36],
  'european-bison':   [1.454,1.70,3.98],
  'eurasian-elk':     [1.412,1.65,4.23],
  reindeer:           [1.16,1.224,3.21],
  'wild-boar':        [1.037,.847,2.12],
  'wild-sow':         [.913,.726,1.84],
  'boar-piglet':      [.642,.386,1.05],
  horse:              [1.147,1.818,4.478],
  'grey-horse':       [1.136,1.793,4.391],
  'draft-horse':      [1.281,1.571,4.188],
  pony:               [1.052,1.074,2.88],
  foal:               [1.017,1.153,3.24],
  donkey:             [1.182,1.239,3.149],
  cow:                [1.305,1.511,3.461],
  'simmental-cow':    [1.323,1.399,3.361],
  'highland-cow':     [1.317,1.121,3.22],
  bull:               [1.388,1.491,3.737],
  calf:               [.891,.916,2.204],
  'water-buffalo':    [1.41,1.39,3.275],
  sheep:              [.884,.786,2.098],
  ram:                [.963,.896,2.349],
  lamb:               [.666,.486,1.429],
  goat:               [1.047,.798,2.234],
  'billy-goat':       [1.136,.857,2.556],
  'goat-kid':         [.727,.41,1.217],
  alpaca:             [1.083,.939,2.681],
  llama:              [1.19,1.154,2.909],
  pig:                [.902,.751,2.021],
  'saddleback-pig':   [1.028,.813,2.084],
  piglet:             [.618,.381,1.07],
  haflinger:          [1.192,1.491,3.951],
  friesian:           [1.239,1.714,4.291],
  mule:               [1.206,1.371,3.411],
  'donkey-foal':      [.951,.734,2.079],
  'pony-foal':        [.861,.663,1.929],
  'brown-swiss':      [1.326,1.409,3.282],
  angus:              [1.371,1.249,3.191],
  galloway:           [1.412,1.147,3.018],
  limousin:           [1.297,1.401,3.473],
  jersey:             [1.179,1.207,2.972],
  'simmental-calf':   [.878,.839,2.103],
  'highland-calf':    [.931,.704,1.981],
  'buffalo-calf':     [1.037,.826,2.127],
  'heath-sheep':      [.894,.697,1.941],
  merino:             [.987,.768,2.027],
  'blackhead-sheep':  [1.014,.834,2.219],
  'shorn-sheep':      [.871,.757,2.063],
  'pygmy-goat':       [.879,.477,1.491],
  'boer-goat':        [1.164,.759,2.114],
  'alpine-goat':      [1.021,.869,2.407],
  mangalica:          [1.083,.682,1.874],
  'vietnamese-pig':   [1.047,.434,1.241],
  'miniature-pig':    [.861,.413,1.209],
  'alpaca-cria':      [.839,.567,1.691],
  'llama-cria':       [.917,.659,1.873],
}
const trotFactor={horse:1.451,'grey-horse':1.457,'draft-horse':1.361,foal:1.481,pig:1.16,'saddleback-pig':1.16,piglet:1.16,'boar-piglet':1.16,
  'wild-boar':1.16,'wild-sow':1.16,'european-bison':1.18,
  haflinger:1.393,friesian:1.429,mule:1.341,'donkey-foal':1.397,'pony-foal':1.437,
  'brown-swiss':1.278,angus:1.229,galloway:1.217,limousin:1.301,jersey:1.349,
  'simmental-calf':1.359,'highland-calf':1.309,'buffalo-calf':1.281,
  'heath-sheep':1.329,merino:1.257,'blackhead-sheep':1.283,'shorn-sheep':1.341,
  'pygmy-goat':1.311,'boer-goat':1.261,'alpine-goat':1.391,
  mangalica:1.139,'vietnamese-pig':1.107,'miniature-pig':1.153,'alpaca-cria':1.349,'llama-cria':1.371}
const equines=new Set(['horse','grey-horse','draft-horse','pony','foal','donkey','haflinger','friesian','mule','donkey-foal','pony-foal'])

// A 65 mm cycle at 20 m/min takes 195 ms. Adapt its scale and contact
// window to the other four ground walkers, with separate running distances.
// Walk distance, duration, fore duty, hind duty, ipsilateral lag, run distance.
export const smallMeasures={
  'wood-mouse':      [.065,.196,.521,.559,.413,.091],
  'common-vole':     [.046,.243,.599,.627,.376,.071],
  'common-shrew':    [.038,.184,.539,.574,.416,.056],
  'edible-dormouse': [.077,.435,.659,.683,.337,.108],
  'european-mole':   [.038,.474,.578,.679,.318,.053]
}

// Seconds per full walk, then walk, trot, gallop and bound travel in metres.
export const prowlMeasures={
  badger:          [.671,.313,.465,.683,.667],
  'pine-marten':   [.573,.309,.438,.718,.794],
  'stone-marten':  [.599,.283,.418,.694,.773],
  polecat:         [.569,.241,.374,.626,.714],
  stoat:           [.402,.134,.198,.315,.374],
  'least-weasel':  [.337,.097,.14,.233,.267],
  otter:           [.698,.357,.511,.786,.943,.774],
}

// Walk distance, duration and fast travel per cycle. The last column
// for semiaquatic species is distance per swim stroke.
export const bankMeasures={
  'house-mouse': [.055,.244,.092],
  'brown-rat': [.117,.545,.178],
  'black-rat': [.106,.488,.151],
  'guinea-pig': [.089,.347,.163],
  'alpine-marmot': [.18,.617,.342],
  'european-hamster': [.108,.368,.176],
  'european-ground-squirrel': [.118,.414,.207],
  // Swimming distance per full cycle at the usual surface pace.
  'eurasian-beaver': [.279,.717,1.402],
  muskrat: [.152,.487,.164],
  coypu: [.219,.575,.349],
  'water-vole': [.092,.383,.161],
}

// Bound period, bound and running distances and optional cautious step
// in SI units. The short step covers roughly one shoulder-to-rump span.
// The hind feet work as a pair. The forefeet take weight one at a time.
export const boundMeasures = {
  'german-giant': [.719,.386,.957,.222],
  'dwarf-rabbit': [.461,.187,.521,.083],
  'domestic-rabbit-kit': [.407,.123,.329,.066],
  'brown-hare': [.342,.336,1.237,.213],
  'wild-rabbit': [.587,.315,.79,.131],
  'red-squirrel': [.489,.228,.468],
  hedgehog: [.703,.116,.116],
  leveret: [.284,.144,.491,.091],
  'rabbit-kit': [.454,.176,.463,.088],
  'mountain-hare': [.321,.251,1.074,.161],
  'domestic-rabbit': [.553,.288,.695,.122],
  'lop-rabbit': [.616,.303,.737,.129]
}

// Ground coverage in one ordinary walk or bound. Juveniles have their
// own tracks rather than a sped-up adult gait.
export const walk={
  'black-cat':.401,'white-cat':.39,'calico-cat':.374,
  'bernese-mountain-dog':1.113,'farm-dog':.746,'farm-terrier':.52,labrador:.943,puppy:.467,
  'airedale-terrier':.882,'chow-chow':.687,pomeranian:.374,
  'turkey-hen':.243381,'turkey-poult':.073667,'guinea-keet':.045282,'domestic-quail':.036937,
  'domestic-pigeon':.073648,'indian-peacock':.411368,peahen:.30775,
  'runner-duck':.192708,'domestic-drake':.14075,'muscovy-duck':.153441,duckling:.045771,gosling:.072904,
  'persian-cat':0.277,
  'persian-kitten':0.148,
  'norwegian-forest-cat':0.436,
  'norwegian-forest-kitten':0.213,
  'siamese-cat':0.405,
  'siamese-kitten':0.207,
  'domestic-cat':.416,kitten:.19,wildcat:.46,lynx:.8,'red-fox':.605,wolf:1.126,
  'brown-bear':1.31,raccoon:.406,'raccoon-dog':.412,'golden-jackal':.784,
  'shepherd-dog':.917,'border-collie':.751,dachshund:.274,
  rooster:.174,hen:.111,chick:.036,turkey:.231,'guinea-fowl':.136,pheasant:.19,'pheasant-hen':.149,
  'grey-partridge':.086,'common-quail':.054,capercaillie:.212,'black-grouse':.151,
  'hazel-grouse':.116,'rock-ptarmigan':.098
}
export const farmDogs=new Set(['border-collie','shepherd-dog','dachshund','bernese-mountain-dog',
  'farm-dog','farm-terrier','labrador','puppy','airedale-terrier','chow-chow','pomeranian'])
export function felineKey(key) {
  return key.endsWith('kitten')||key.endsWith('-cat')||key==='lynx'||key==='wildcat'
}
// Overground feline trot. Scale by individual print spacing so the
// clock also works for a hidden animal without a loaded skeleton.
export function felineTrotTravel(key) {
  return walk[key]*(key==='black-cat'||key==='white-cat'?1.31:1.442)
}
export function canidKey(key) {
  return farmDogs.has(key)||key==='wolf'||key==='red-fox'||key==='golden-jackal'||key==='raccoon-dog'
}
// The shorter second walk still has four separate ground contacts.
export function raccoonTravel(gait){
  return gait==='run'?.884:gait==='trot'?.439:gait==='stalk'?.246:walk.raccoon
}
// Representative running walk and canter distances (period × speed).
export function bearTravel(gait){
  return gait==='trot'?.725*2.5:gait==='run'?.584*3.2:walk['brown-bear']
}
// Normalized print spacing from the six retrievers. Keep population
// clocks independent of visibility, rig choice and the kinematic curves.
export function canidTravel(key,gait) {
  return walk[key]*(gait==='trot'?2.304/1.874:gait==='run'?4.327/1.874:1)
}
// Foot travel per radian of yaw. Solitary hunters have no herd clearance.
export function pivotRadius(p) {
  return p.clearance?p.clearance*1.078:animalSpecies[p.key].motion==='stride'?walk[p.key]*.53:0
}
export function travelGait(key,p,state,speed,afloat=true) {
  const {motion}=animalSpecies[key]
  const fast=speed>p.speed*1.418,race=speed>p.speed*2.941
  if(smallMeasures[key])return fast?'run':'walk'
  if(motion==='hoof')return race?equines.has(key)&&speed<p.speed*4.75?'canter':'gallop':fast?'trot':'walk'
  if(state==='herd'&&key==='border-collie'&&speed<.41)return 'herd'
  if(motion==='stride')return state==='stalk'&&key!=='brown-bear'?'stalk':race?'run':fast?'trot':'walk'
  if(afloat&&(motion==='paddle'||key==='otter'))return 'swim'
  if(motion==='prowl')return race?key==='badger'?'run':'bound':fast?'trot':'walk'
  if(motion==='bound')return fast?'run':boundMeasures[key][3]&&speed<p.speed*.741?'walk':'bound'
  return motion==='amble'&&key!=='hedgehog'&&fast?'run':'walk'
}

// Speed at which the bison covers its full gallop stride, in m/s.
const bisonPace=7.24
export function gallopLength(key,run,speed=0) {
  // A heavy runner keeps its cadence and shortens the stride as it slows.
  // The share between the two is estimated. Only one speed was filmed.
  if(key==='european-bison'&&speed>0)return run*Math.min(1.12,Math.max(.42,(speed/bisonPace)**.7))
  // A young, short-backed animal cannot plant the hind pad inside the
  // forefoot. The same stride length drives both travel and the rig.
  if(key==='piglet'||key==='boar-piglet')return run*.756
  if(key==='miniature-pig')return run*.914
  if(key==='lamb')return run*.892
  // The filmed kid makes two short, high play bounds, travelling
  // about 1.2–1.7 standing heights between consecutive hind prints.
  if(key==='goat-kid')return run*.536
  if(key==='alpaca'||key==='alpaca-cria')return run*.669
  if(key==='llama'||key==='llama-cria')return run*.704
  return run*(key==='foal'?1.187:equines.has(key)?1.365:1)
}

export const trotLength=(key,stride)=>stride*(trotFactor[key]??1.324)

// Distance per full cycle, not the distance between two opposite feet.
// This stays independent of whether the actor is in the view frustum.
export function strideLength(key,profile,state,speed=0,afloat=true) {
  const foot=walk[key],hoof=hoofMeasures[key]
  if(smallMeasures[key])return smallMeasures[key][travelGait(key,profile,state,speed,afloat)==='run'?5:0]
  if(bankMeasures[key])return bankMeasures[key][travelGait(key,profile,state,speed,afloat)==='walk'?0:2]
  if(prowlMeasures[key]){
    const gait=travelGait(key,profile,state,speed,afloat)
    return prowlMeasures[key][gait==='swim'?5:gait==='bound'?4:gait==='run'?3:gait==='trot'?2:1]
  }
  if(boundMeasures[key]){
    const gait=travelGait(key,profile,state,speed,afloat)
    return boundMeasures[key][gait==='run'?2:gait==='walk'&&boundMeasures[key][3]?3:1]
  }
  if(!foot&&!hoof)return Math.max(.02,profile.speed*.76)
  const gait=travelGait(key,profile,state,speed,afloat)
  if(hoof){
    if(gait==='canter')return hoof[2]*.747
    if(gait==='gallop')return gallopLength(key,hoof[2],speed)
    if(gait==='trot')return trotLength(key,hoof[1])
    return hoof[1]
  }
  if(gait==='walk'||gait==='swim')return foot
  if(gait==='herd')return foot*.2245
  const {motion}=animalSpecies[key]
  if(key==='brown-bear')return bearTravel(gait)
  if(key==='raccoon')return raccoonTravel(gait)
  if(motion==='stride'&&canidKey(key)&&gait!=='stalk')return canidTravel(key,gait)
  if(motion==='stride'&&gait==='trot'&&felineKey(key))return felineTrotTravel(key)
  if(motion==='stride')return foot*(gait==='stalk'?.669:gait==='trot'?1.352:2.174)
  return foot*(gait==='run'?1.79:1)
}

// Forward launch, median of 110 twelve-metre Harris's hawk crossings.
// Scale the clock and speed to the local flight. Only the horizontal
// component transfers from perch launches to a take-off with prey.
const exitSpeed=[0,81,249,429,541,603,678,756,822,887,947,1000]
const area=[0],lastExit=exitSpeed.length-1
for(let i=1;i<=lastExit;i++)area.push(area[i-1]+(exitSpeed[i-1]+exitSpeed[i])*.5)

export function departureSpan(key) {
  switch(key) {
    case 'kestrel': return .5
    case 'tawny-owl':case 'barn-owl': return .87
    case 'buzzard':case 'red-kite':case 'eagle-owl':return 1.1
    default: return 0
  }
}

// The specimen study evaluates absolute time. The population integrates
// speed. Both use the same piecewise-linear curve and its exact integral.
export function departure(time,span,distance=false) {
  if(time<=0)return 0
  if(time>=span)return distance?time-span+span*area[lastExit]/(1000*lastExit):1
  const p=time*lastExit/span,i=Math.min(lastExit-1,Math.floor(p)),u=p-i
  const speed=exitSpeed[i]+(exitSpeed[i+1]-exitSpeed[i])*u
  return distance?(area[i]+.5*(exitSpeed[i]+speed)*u)*span/(1000*lastExit):speed*.001
}
