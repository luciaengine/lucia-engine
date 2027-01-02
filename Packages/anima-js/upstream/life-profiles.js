import { animalSpecies, regionalAnimalKeys } from './animals.js'
import { habitatRules } from './ecology.js'

// Game-scale defaults, in metres and seconds. The groups below set locomotion,
// perception range, closest approach to an observer, rest and food choices.
// A host can override an individual profile when making its local population.
const profiles={}
const split=words=>Object.freeze([...new Set(words.split(' ').filter(Boolean))])
const flies='house-fly common-midge common-mosquito'
const small=flies+' garden-ant common-earwig earwig'
const insects=small+' ladybird firebug great-green rose-chafer'
const wings=flies+' hoverfly small-white meadow-brown common-blue'
const burrowers='common-vole wood-mouse common-shrew house-mouse'
const frogs='common-frog tree-frog marsh-frog'
const lizards='sand-lizard wall-lizard'
const snails='roman-snail red-slug'
const fish='roach stickleback'
const songbirds='house-sparrow tree-sparrow chaffinch robin goldfinch blackbird linnet starling blue-tit great-tit'
const worms='earthworm '+insects
const fliers='barn-swallow house-martin swift'
function assign(keys,defaults,changes={}) {
  for(const key of split(keys)) {
    const p={...defaults,...changes},entry=animalSpecies[key],habitat=habitatRules[key]
    if(!entry||!habitat||profiles[key]) throw new RangeError('Bad regional profile '+key)
    for(const field of ['food','prey','refuge','nursery']) p[field]=split(p[field]??'')
    p.key=key
    p.layer=habitat.layer
    p.kind=entry.kind
    p.reach??=Math.min(0.25,(entry.length??0.1)*0.43)
    p.hit??=Math.max(0.019,p.reach*0.49)
    p.breedFrom??=Math.max(3,habitat.start)
    p.breedTo??=Math.min(8,habitat.end)
    profiles[key]=Object.freeze(p)
  }
}
const bug={speed:0.067,dash:0.172,vision:0.35,alarm:0.15,refuge:'leaf grass litter',nursery:'leaf litter',
  food:'leaf',reach:0.007,hit:0.008,escape:'hide',attack:'bite'}
const flutter={...bug,speed:0.39,dash:0.86,vision:1.72,alarm:0.53,air:0.23,escape:'flush',
  food:'flower',refuge:'flower leaf grass',nursery:'leaf'}
assign('bumblebee hoverfly honeybee red-mason-bee hawk-moth',flutter,{nursery:'cavity nest leaf',speed:0.518})
assign('small-white brimstone orange-tip peacock small-tortoiseshell red-admiral common-blue meadow-brown old-world-swallowtail marbled-white comma speckled-wood',flutter)
assign('rose-chafer',flutter,{food:'flower fruit',nursery:'wood litter',speed:0.28})
assign('dragonfly damselfly',flutter,{attack:'snatch',prey:flies,speed:0.818,dash:1.46,food:'gnats',air:0.35,
  vision:2.4,reach:0.023,hit:0.028,nursery:'water',refuge:'reed leaf'})
assign('european-hornet',flutter,{prey:wings+' honeybee',attack:'snatch',food:'fruit flower',
  nursery:'cavity nest',reach:0.018,hit:0.032,speed:0.64,dash:1.45,air:0.49})
assign('house-fly',flutter,{food:'fruit litter flower',speed:0.239,dash:0.72,alarm:0.186,air:0.079,nursery:'litter'})
assign('common-mosquito common-midge',flutter,{speed:0.173,dash:0.374,air:0.306,social:0.38,alarm:0.14,
  nursery:'water',refuge:'reed leaf grass',food:'flower sap',vision:0.718})
assign('ladybird',bug,{prey:'',food:'aphids',speed:0.031,air:0.081,escape:'flush'})
assign('great-green',bug,{food:'grass leaf',prey:small,dash:0.48,air:0.087,escape:'jump'})
assign('earwig common-earwig cockroach',bug,{prey:'garden-ant',food:'litter fruit leaf',refuge:'wood litter stone'})
assign('garden-ant',bug,{food:'seed fruit sap',refuge:'nest soil',nursery:'nest',social:0.18,speed:0.028})
assign('firebug',bug,{food:'seed leaf',social:0.17,speed:0.029})
assign('european-stag',bug,{food:'sap fruit',refuge:'wood cavity',nursery:'wood',speed:0.06,air:0.215,escape:'flush'})
assign('pond-skater',bug,{food:'gnats',prey:flies,water:true,speed:0.137,dash:0.59,refuge:'reed water',nursery:'water'})
assign('lesser-glow-worm',flutter,{speed:.393,dash:.579,alarm:.116,vision:1.168,air:.186,aloft:true,
  food:'dew',refuge:'leaf grass',nursery:'soil',sex:'m'})
assign('glow-worm',bug,{speed:0.004,dash:0.013,alarm:0.044,refuge:'grass litter',food:'dew',nursery:'soil'})
assign('earthworm',bug,{speed:0.011,dash:0.033,alarm:0.136,escape:'burrow',refuge:'soil burrow',nursery:'soil',food:'litter soil'})
assign(snails,bug,{speed:0.0044,dash:0.007,vision:0.271,alarm:0.13,food:'leaf litter fruit',nursery:'soil',
  escape:'withdraw',refuge:'litter leaf stone',reach:0.026})
const mouse={speed:0.152,dash:0.744,vision:1.29,alarm:0.82,refuge:'burrow hedge grass wood',
  nursery:'burrow',food:'seed grass fruit',attack:'bite',reach:0.044,hit:0.026,escape:'hide'}
assign('common-vole',mouse)
assign('wood-mouse',mouse,{food:'seed nut fruit',speed:0.206,dash:0.897,prey:small})
assign('common-shrew',mouse,{speed:0.189,prey:worms+' red-slug',food:'larvae',refuge:'litter wood hedge burrow',nursery:'burrow litter'})
assign('european-mole',mouse,{speed:0.073,dash:0.218,vision:0.51,alarm:0.32,prey:'earthworm red-slug common-earwig',
  food:'larvae',refuge:'burrow soil',escape:'burrow',reach:0.075})
assign('edible-dormouse',mouse,{speed:0.134,dash:0.69,food:'nut fruit seed',refuge:'cavity tree wood',nursery:'cavity nest',climb:true})
assign('red-squirrel',mouse,{speed:0.44,dash:1.982,alarm:1.67,vision:3.8,food:'nut seed fruit',
  refuge:'tree cavity branch',nursery:'nest cavity tree',climb:true,reach:0.115})
assign('hedgehog',mouse,{speed:0.162,dash:0.429,alarm:0.91,vision:1.57,food:'larvae litter',
  prey:worms+' '+snails,escape:'freeze',refuge:'hedge litter wood',nursery:'litter hedge',reach:0.116})
assign('brown-hare',mouse,{speed:.54,dash:4.34,alarm:3.81,vision:6.51,
  refuge:'grass hedge',nursery:'grass hedge',food:'grass leaf',reach:.227,young:'leveret'})
assign('wild-rabbit',mouse,{speed:.397,dash:2.38,alarm:2.72,vision:5.25,
  refuge:'burrow grass hedge',nursery:'burrow',food:'grass leaf',reach:.162,social:.74,young:'rabbit-kit'})
assign('domestic-cat',mouse,{family:'domestic-cat',young:'kitten',speed:0.53,dash:2.1,vision:5.47,alarm:0.638,food:'bowl',clearance:.236,
  prey:burrowers+' '+lizards+' '+songbirds,refuge:'porch hedge wood',nursery:'porch shelter',
  attack:'pounce',reach:0.172,hit:0.118,stealth:0.32})
assign('red-fox',mouse,{speed:0.767,dash:3,vision:7.39,alarm:2.62,food:'fruit',
  prey:burrowers+' '+frogs+' wild-rabbit pheasant earthworm',refuge:'burrow hedge woodland',nursery:'burrow',
  attack:'pounce',reach:0.273,hit:0.173,stealth:0.448,breedTo:5})
assign('common-pipistrelle',flutter,{speed:2.14,dash:3.51,vision:3.87,air:1.32,alarm:0.76,aloft:true,
  attack:'snatch',prey:wings,food:'gnats',reach:0.032,hit:0.06,refuge:'cavity roof',nursery:'cavity roof'})
const herp={speed:0.092,dash:0.534,vision:0.97,alarm:0.47,refuge:'stone grass wood',nursery:'soil stone',
  food:'larvae',prey:small,reach:0.044,hit:0.035,attack:'snap',escape:'hide'}
assign(frogs,herp,{speed:0.113,dash:0.481,attack:'tongue',reach:0.082,hit:0.047,
  prey:insects,refuge:'water reed grass',nursery:'water',escape:'jump'})
assign('fire-salamander alpine-salamander',herp,{speed:0.054,dash:0.168,prey:worms+' red-slug',
  refuge:'wood stone litter',nursery:'water stone',reach:0.063})
assign(lizards,herp,{speed:0.167,dash:0.81,vision:1.63,alarm:0.91,bask:true,reach:.094})
assign('slow-worm',herp,{speed:0.055,dash:0.177,prey:'red-slug earthworm',reach:0.119,refuge:'grass wood litter'})
assign('grass-snake',herp,{speed:0.205,dash:0.76,vision:2.79,alarm:1.32,prey:frogs+' '+fish,
  reach:0.321,hit:0.096,refuge:'water reed wood',bask:true,food:''})
assign('adder smooth-snake',herp,{speed:0.144,dash:0.537,vision:1.84,alarm:0.942,prey:lizards+' '+burrowers+' slow-worm',
  reach:0.239,hit:0.091,stealth:0.29,bask:true,food:''})
assign(fish,herp,{speed:0.251,dash:0.712,vision:1.51,alarm:0.537,water:true,submerged:true,social:0.68,
  food:'plankton larvae',prey:flies,refuge:'reed water',nursery:'water reed',reach:0.056,hit:0.031})
const swimmer={...herp,water:true,submerged:true,prey:'',food:'plankton',refuge:'water stone',nursery:'water',
  vision:2.5,alarm:.81,speed:.25,dash:.99,reach:.065,hit:.039}
assign('brown-trout',swimmer,{prey:'stickleback '+flies,food:'larvae',speed:.38,dash:1.32})
assign('european-eel',swimmer,{prey:fish,food:'larvae',speed:.5,dash:1.1,refuge:'stone reed'})
assign('atlantic-herring',swimmer,{social:1.26,clearance:.26})
assign('atlantic-mackerel',swimmer,{social:1.46,clearance:.355,speed:.418,dash:1.76})
assign('atlantic-cod european-sea-bass',swimmer,{prey:'atlantic-herring shore-crab',food:'shrimp',speed:.48,dash:1.61})
assign('common-stingray',swimmer,{prey:'shore-crab',food:'shrimp',speed:.43,dash:1.34})
assign('harbour-seal',swimmer,{prey:'atlantic-herring atlantic-mackerel atlantic-cod',food:'squid',speed:1.1,dash:2.16,
  vision:6.4,alarm:1.8,clearance:.64,reach:.81,hit:.19})
assign('moon-jellyfish',swimmer,{speed:.033,dash:.044,vision:.03,alarm:.012})
assign('shore-crab',herp,{speed:.053,dash:.23,prey:'',food:'mussel',refuge:'stone',nursery:'water',vision:.52,alarm:.21})
assign('common-starfish',herp,{speed:.00112,dash:.0016,prey:'',food:'mussel',refuge:'stone',nursery:'water',vision:.045,alarm:.02})

// Distances, acceleration and reaction radii are game conventions. For
// adult coat variants use a shared family and explicit sexes. Young can
// follow a parent even when their coat and their adult's use different GLBs.
const browsers={speed:.908,dash:5.82,vision:13,alarm:7.53,escape:'hide',food:'grass leaf shoot fruit',
  refuge:'woodland thicket hedge',nursery:'thicket grass',reach:.72,hit:.23,social:4.63,clearance:.47}
function family(base,male,female,young,kid,breeding) {
  const pair={...base,family:male,breedFrom:breeding[0],breedTo:breeding[1]}
  assign(male,pair,{sex:'m'})
  assign(female,pair,{sex:'f',young})
  if(young) assign(young,pair,{...kid,juvenile:true,mother:female,adultMale:male,adultFemale:female})
}
family({...browsers,speed:1.04,dash:6.79,reach:1.09,clearance:.57},'red-deer','red-hind','red-deer-calf',
  {reach:.5,dash:4.92,clearance:.324},[9,10])
family({...browsers,speed:.752,dash:5.74,alarm:6.18,reach:.621,clearance:.337,social:3.1},'roe-deer','roe-doe','roe-fawn',
  {reach:.32,dash:3.72,clearance:.208},[7,8])
family({...browsers,reach:.871},'fallow-deer','fallow-doe',undefined,null,[10,11])
assign('sika-deer',browsers,{speed:.815,reach:.741,clearance:.408,breedFrom:9,breedTo:11})
family({speed:.714,dash:4.34,vision:9.11,alarm:4.63,escape:'hide',food:'acorn root nut fruit grain soil',
  refuge:'thicket woodland reed hedge',nursery:'thicket reed',reach:.873,hit:.155,attack:'bite',
  prey:'earthworm garden-ant',social:3.65,clearance:.443},'wild-boar','wild-sow','boar-piglet',
  {speed:.423,dash:2.99,reach:.316,clearance:.18,prey:''},[11,1])
assign('chamois alpine-ibex mouflon',browsers,{refuge:'ridge stone woodland',nursery:'ridge grass',
  speed:.688,dash:4.92,vision:11.2,reach:.679,clearance:.39,breedFrom:10,breedTo:12})
assign('european-bison',browsers,{speed:.934,dash:5.1,alarm:6.52,social:6.89,reach:1.47,clearance:.854,breedFrom:8,breedTo:10})
assign('eurasian-elk',browsers,{food:'shoot leaf reed grass',speed:1.12,dash:6.79,reach:1.31,clearance:.783,social:0,breedFrom:9,breedTo:10})
assign('reindeer',browsers,{food:'lichen grass leaf',speed:1.03,dash:6.3,reach:.96,social:5.61,breedFrom:9,breedTo:11})
const rabbits='brown-hare wild-rabbit mountain-hare leveret rabbit-kit'
const rabbitsPrey=burrowers+' water-vole european-hamster european-ground-squirrel '+rabbits
assign('leveret',mouse,{food:'grass leaf',refuge:'grass hedge',nursery:'grass',speed:.27,dash:1.53,vision:2.72,
  juvenile:true,mother:'brown-hare',adultMale:'brown-hare',adultFemale:'brown-hare',escape:'freeze',social:.73,reach:.087})
assign('rabbit-kit',mouse,{food:'grass leaf',speed:.216,dash:1.23,vision:2.45,alarm:1.27,refuge:'burrow grass hedge',
  juvenile:true,mother:'wild-rabbit',adultMale:'wild-rabbit',adultFemale:'wild-rabbit',social:.66,reach:.073})
assign('mountain-hare',mouse,{speed:.464,dash:3.68,alarm:3.72,vision:6.13,reach:.215,
  food:'leaf shoot grass',refuge:'grass ridge stone',nursery:'grass stone'})
assign('alpine-marmot',mouse,{speed:.323,dash:1.74,alarm:2.95,vision:5.41,social:1.13,reach:.283,food:'grass shoot root'})
assign('european-hamster european-ground-squirrel',mouse,{speed:.247,dash:1.24,alarm:1.61,vision:3.01,
  food:'seed grain grass',prey:'garden-ant',reach:.141})
const waterRodent={...mouse,water:true,speed:.41,dash:1.61,alarm:2.22,vision:4.39,refuge:'reed lodge water burrow',
  nursery:'lodge burrow',food:'reed root grass shoot',reach:.24,social:1.26}
assign('eurasian-beaver',waterRodent,{reach:.479,speed:.617,dash:1.95,vision:6.35,food:'wood bark leaf shoot',social:2.63})
assign('coypu',waterRodent,{reach:.316,speed:.523})
assign('muskrat',waterRodent)
assign('water-vole',waterRodent,{speed:.242,dash:.852,alarm:1.25,vision:2.38,reach:.095,social:.44})
const hunters={...mouse,speed:.637,dash:3.14,vision:6.27,alarm:2.25,reach:.267,hit:.132,
  prey:burrowers,stealth:.43,attack:'pounce',food:'fruit',refuge:'woodland hedge burrow',nursery:'burrow cavity'}
assign('badger',hunters,{speed:.466,dash:2.61,reach:.393,hit:.13,food:'root nut fruit',prey:worms+' '+snails+' common-vole',attack:'bite'})
assign('pine-marten stone-marten',hunters,{prey:burrowers+' red-squirrel edible-dormouse '+songbirds,
  reach:.231,attack:'pounce',climb:true,refuge:'tree cavity roof hedge',nursery:'cavity roof'})
assign('polecat',hunters,{prey:burrowers+' '+frogs+' rabbit-kit',speed:.479,reach:.209,hit:.106})
assign('stoat least-weasel',hunters,{prey:burrowers+' water-vole rabbit-kit',speed:.324,dash:2.26,reach:.147,hit:.083})
assign('otter',hunters,{water:true,speed:.827,dash:2.793,reach:.401,hit:.183,attack:'bite',prey:fish+' '+frogs,
  food:'crayfish',refuge:'reed water burrow',nursery:'burrow'})
assign('wolf',hunters,{speed:1.17,dash:6.74,vision:16.31,alarm:6.34,reach:.792,hit:.331,social:4.76,
  prey:rabbitsPrey+' roe-fawn red-deer-calf boar-piglet',food:'carrion',refuge:'woodland thicket'})
assign('lynx',hunters,{speed:.82,dash:5.76,vision:11.52,alarm:4.96,reach:.538,hit:.271,stealth:.29,
  prey:rabbitsPrey+' roe-fawn pheasant pheasant-hen',food:'carrion',climb:true})
assign('wildcat',hunters,{speed:.471,dash:2.96,vision:6.23,alarm:2.45,reach:.247,hit:.117,stealth:.28,
  prey:burrowers+' water-vole rabbit-kit '+songbirds})
assign('brown-bear',hunters,{speed:.87,dash:4.32,vision:10.15,alarm:5.33,reach:1.019,hit:.263,attack:'bite',
  food:'fruit nut root honey carrion',refuge:'woodland thicket',nursery:'cave',prey:'garden-ant roe-fawn'})
assign('raccoon raccoon-dog',hunters,{speed:.48,dash:2.42,reach:.32,attack:'bite',food:'fruit grain nut',
  prey:insects+' '+frogs+' '+snails+' common-vole'})
assign('golden-jackal',hunters,{speed:.815,dash:4.13,reach:.489,vision:8.51,hit:.219,food:'fruit carrion',
  prey:rabbitsPrey+' pheasant grey-partridge'})

const bird={speed:0.285,dash:2.41,air:1.04,vision:3.26,alarm:1.81,escape:'flush',
  prey:worms,food:'fruit seed',refuge:'branch tree hedge',nursery:'nest hedge',attack:'peck'}
assign('blackbird song-thrush starling',bird,{prey:worms+' '+snails,vision:3.74})
assign('robin blue-tit great-tit wren nuthatch black-redstart white-wagtail cuckoo',bird,{nursery:'nest cavity hedge',food:'larvae seed fruit'})
assign('great-spotted-woodpecker green-woodpecker',bird,{prey:insects,refuge:'tree branch',nursery:'cavity',food:'larvae nut'})
assign('house-sparrow tree-sparrow chaffinch goldfinch yellowhammer linnet bullfinch skylark',bird,
  {food:'seed grass',prey:small,social:0.92,nursery:'nest hedge cavity grass'})
assign('wood-pigeon feral-pigeon collared-dove',bird,{food:'grain seed fruit leaf',prey:'',social:1.42,nursery:'nest roof tree'})
assign('jay magpie carrion-crow jackdaw',bird,{vision:4.811,alarm:2.51,dash:3.55,
  prey:worms+' '+snails+' common-vole wood-mouse',food:'nut fruit seed',refuge:'tree branch roof'})
const galliform={...bird,speed:.483,dash:3.64,clearance:.178,refuge:'grass hedge',nursery:'grass',food:'seed grain fruit',social:1.649}
assign('pheasant',galliform,{family:'pheasant',sex:'m'})
assign('pheasant-hen',galliform,{family:'pheasant',sex:'f'})
assign('common-quail grey-partridge',galliform,{speed:.31,dash:2.83,air:.76,reach:.105})
assign('capercaillie black-grouse hazel-grouse rock-ptarmigan',galliform,
  {vision:5.52,alarm:3.18,refuge:'tree thicket ridge grass',food:'shoot fruit seed',nursery:'grass thicket'})
assign(fliers,bird,{speed:2.07,dash:3.86,air:1.18,aloft:true,attack:'snatch',prey:wings,food:'gnats',
  refuge:'roof branch',nursery:'nest roof',hit:0.086,social:1.18,vision:5.72})
const raptor={...bird,speed:1.72,dash:3.8,vision:8.39,alarm:3.02,air:1.84,reach:0.031,hit:0.091,
  prey:burrowers+' '+lizards,food:'',refuge:'tree branch roof',nursery:'nest tree',attack:'dive',stealth:0.35}
assign('kestrel buzzard red-kite',raptor,{aloft:true,prey:burrowers+' '+lizards+' '+frogs+' '+insects})
assign('tawny-owl barn-owl eagle-owl',raptor,{prey:burrowers+' '+frogs+' '+songbirds,
  nursery:'cavity nest roof',stealth:0.218})
assign('peregrine sparrowhawk',raptor,{prey:songbirds+' feral-pigeon wood-pigeon collared-dove',attack:'snatch',dash:5.15,aloft:true})
assign('grey-heron great-egret white-stork crane',bird,{wades:true,prey:fish+' '+frogs+' '+burrowers+' earthworm grass-snake',
  vision:4.318,dash:2.742,reach:0.261,hit:0.104,food:'larvae',refuge:'reed water tree',nursery:'nest reed tree'})
assign('kingfisher common-tern cormorant black-headed-gull',raptor,{prey:fish+' '+flies,food:'larvae',reach:0.062,
  aloft:true,refuge:'branch water stone',nursery:'nest burrow reed',vision:5.808,air:1.24})
const duck={...bird,water:true,speed:0.521,dash:1.75,food:'algae reed grass',prey:'',attack:'dabble',
  refuge:'water reed',nursery:'nest reed',social:1.183,reach:0.22,vision:3.723}
assign('mute-swan greylag-goose canada-goose',duck,{alarm:1.525})
assign('mallard coot moorhen tufted-duck',duck,{prey:small+' '+snails,food:'algae reed larvae',reach:0.164})
assign('great-crested-grebe',duck,{prey:fish+' '+insects,food:'larvae',reach:0.189})

// The same movement and social rules work on a managed patch. Each
// species keeps its own reach, body clearance and food preferences.
const paddock={...browsers,alarm:1.59,refuge:'barn shade tree',nursery:'barn grass',food:'grass hay grain',social:4.29}
assign('horse grey-horse draft-horse',paddock,{family:'horse',young:'foal',speed:1.37,dash:8.48,clearance:.734,reach:1.32})
assign('foal',paddock,{family:'horse',juvenile:true,mother:'horse',adultFemale:'horse',adultMale:'horse',reach:.68,clearance:.381})
family({...paddock,speed:.841,dash:4.13,reach:1.176,clearance:.818},'bull','cow','calf',
  {reach:.548,clearance:.369,speed:.698},[1,12])
family({...paddock,alarm:2.08,speed:.663,dash:3.37,reach:.53,social:2.09,clearance:.39},'ram','sheep','lamb',
  {reach:.276,clearance:.217},[8,1])
family({...paddock,speed:.735,dash:3.96,food:'leaf shoot grass hay',reach:.548,social:2.21,clearance:.336},
  'billy-goat','goat','goat-kid',{reach:.255,clearance:.18},[8,2])
assign('pig saddleback-pig',paddock,{family:'pig',young:'piglet',speed:.643,dash:3.15,reach:.82,clearance:.467,
  food:'root grain fruit soil acorn',prey:'earthworm'})
assign('piglet',paddock,{family:'pig',juvenile:true,mother:'pig',adultMale:'pig',adultFemale:'pig',speed:.457,dash:2.318,
  reach:.27,social:1.2,clearance:.141,food:'grain root fruit'})
assign('border-collie shepherd-dog dachshund',mouse,{family:'farm-dog',young:'puppy',speed:.812,dash:4.416,vision:7.8,alarm:1.72,food:'bowl',
  refuge:'barn shade tree',nursery:'barn',reach:.36,clearance:.298})
assign('kitten',mouse,{speed:.449,dash:1.609,food:'bowl',prey:flies,social:.685,juvenile:true,
  mother:'domestic-cat',family:'domestic-cat',adultMale:'domestic-cat',adultFemale:'domestic-cat',reach:.147,clearance:.1})
for(const [adult,baby,speed,dash,kidSpeed,kidDash,reach,room] of [
  ['persian-cat','persian-kitten',.441,2.025,.354,1.271,.173,.221],
  ['norwegian-forest-cat','norwegian-forest-kitten',.586,2.451,.479,1.654,.224,.28],
  ['siamese-cat','siamese-kitten',.59,2.642,.453,1.706,.191,.246],
]){
  const cat={...mouse,family:adult,refuge:'porch barn hedge wood',nursery:'porch barn shelter',food:'bowl'}
  assign(adult,cat,{speed,dash,vision:5.47,alarm:.638,young:baby,reach,clearance:room,
    prey:burrowers+' '+lizards+' '+songbirds,attack:'pounce',hit:reach*.634,stealth:.32})
  assign(baby,cat,{speed:kidSpeed,dash:kidDash,prey:flies,social:room*3,juvenile:true,
    mother:adult,adultMale:adult,adultFemale:adult,reach:reach*.61,clearance:room*.476})
}
family({...galliform,food:'grain seed fruit',refuge:'barn hedge',nursery:'nest barn',alarm:1.39},
  'rooster','hen','chick',{speed:.27,dash:.773,air:0,escape:'hide',clearance:.063,reach:.064},[2,10])

// Domestic young use the corresponding rig at birth. A shared juvenile
// (for example a lamb) remembers the breed of the parent it follows.
assign('haflinger friesian',paddock,{family:'horse',young:'foal',speed:1.27,dash:8.1,clearance:.709,reach:1.28})
assign('pony',paddock,{family:'pony',young:'pony-foal',speed:.874,dash:5.7,clearance:.52,reach:.85})
assign('mule',paddock,{family:'mule',speed:1.14,dash:6.25,clearance:.67,reach:1.11})
assign('donkey',paddock,{family:'donkey',young:'donkey-foal',speed:1.025,dash:4.4,reach:.93,clearance:.61})
assign('water-buffalo',paddock,{family:'water-buffalo',young:'buffalo-calf',speed:.78,dash:4.52,reach:1.267,clearance:.871,food:'reed grass hay'})
assign('highland-cow',paddock,{family:'bull',sex:'f',young:'highland-calf',speed:.827,dash:4.09,reach:1.087,clearance:.78})
assign('simmental-cow',paddock,{family:'bull',sex:'f',young:'simmental-calf',speed:.874,dash:4.21,reach:1.185,clearance:.787})
assign('brown-swiss angus galloway limousin jersey',paddock,
  {family:'bull',sex:'f',young:'calf',speed:.853,dash:4.18,reach:1.12,clearance:.795,breedFrom:1,breedTo:12})
assign('heath-sheep merino blackhead-sheep shorn-sheep',paddock,
  {family:'ram',sex:'f',young:'lamb',alarm:2.08,speed:.676,dash:3.37,reach:.53,social:2.67,clearance:.384,breedFrom:8,breedTo:1})
assign('pygmy-goat boer-goat alpine-goat',paddock,
  {family:'billy-goat',sex:'f',young:'goat-kid',speed:.724,dash:3.57,food:'leaf shoot grass hay',reach:.491,social:2.16,clearance:.315,breedFrom:8,breedTo:2})
assign('alpaca',paddock,{family:'alpaca',young:'alpaca-cria',speed:.822,dash:4.7,reach:.774,social:2.97,clearance:.451})
assign('llama',paddock,{family:'llama',young:'llama-cria',speed:.893,dash:4.97,reach:.871,social:2.97,clearance:.479})
for(const [young,adult,speed,dash,reach,clearance] of [
  ['donkey-foal','donkey',.765,3.8,.51,.29],['pony-foal','pony',.745,3.6,.431,.237],
  ['highland-calf','highland-cow',.681,3.38,.491,.338],['simmental-calf','simmental-cow',.719,3.84,.566,.383],
  ['buffalo-calf','water-buffalo',.682,3.32,.568,.381],
  ['alpaca-cria','alpaca',.561,3.41,.34,.199],['llama-cria','llama',.63,3.58,.42,.24]
]){
  const family=profiles[adult].family
  assign(young,paddock,{family,speed,dash,reach,clearance,juvenile:true,mother:adult,
    adultMale:family==='bull'?'bull':adult,adultFemale:adult})
}
assign('mangalica vietnamese-pig miniature-pig',paddock,{family:'pig',young:'piglet',speed:.523,dash:2.65,reach:.599,clearance:.357,
  food:'root grain fruit soil acorn',prey:'earthworm'})
assign('domestic-rabbit lop-rabbit german-giant dwarf-rabbit',mouse,{family:'domestic-rabbit',young:'domestic-rabbit-kit',
  speed:.326,dash:1.85,alarm:1.17,food:'grass hay leaf root',reach:.146,social:.716,clearance:.142,refuge:'barn burrow grass',nursery:'barn burrow'})
assign('domestic-rabbit-kit',mouse,{family:'domestic-rabbit',juvenile:true,mother:'domestic-rabbit',
  adultFemale:'domestic-rabbit',adultMale:'domestic-rabbit',speed:.196,dash:.912,reach:.081,social:.69,
  clearance:.063,food:'grass hay leaf',refuge:'barn burrow grass'})
assign('guinea-pig',mouse,{speed:.219,dash:.727,vision:1.24,food:'grass hay leaf fruit',refuge:'barn grass shelter',
  nursery:'barn shelter',reach:.083,clearance:.098,social:.71,escape:'freeze'})
assign('house-mouse',mouse,{speed:.179,dash:.941,food:'grain seed fruit',refuge:'barn shelter hedge wood',nursery:'barn nest',reach:.038})
assign('brown-rat',mouse,{speed:.294,dash:1.44,vision:1.96,food:'grain bowl fruit root',prey:'earthworm',refuge:'burrow barn wood reed',
  reach:.093,alarm:1.12,social:.633,clearance:.113})
assign('black-rat',mouse,{speed:.337,dash:1.56,vision:2.15,food:'grain fruit nut',refuge:'barn wood hedge',nursery:'barn cavity',reach:.08,
  alarm:1.18,social:.541,clearance:.104})
assign('farm-terrier',mouse,{family:'farm-dog',young:'puppy',speed:.657,dash:3.74,vision:5.48,alarm:1.87,
  food:'bowl',refuge:'barn shade tree',nursery:'barn',reach:.251,clearance:.205,social:2.1,attack:'pounce',
  prey:'brown-rat black-rat house-mouse common-vole',hit:.12,stealth:.51})
assign('bernese-mountain-dog farm-dog labrador',mouse,{family:'farm-dog',young:'puppy',speed:.811,dash:4.3,vision:7.8,
  alarm:2.43,food:'bowl',refuge:'barn shade tree',nursery:'barn',reach:.34,clearance:.311,social:2.4})
assign('airedale-terrier',mouse,{family:'farm-dog',young:'puppy',speed:.79,dash:4.3,vision:7.8,alarm:1.9,
  food:'bowl',refuge:'barn shade tree',nursery:'barn',reach:.34,clearance:.3,social:2.3,attack:'pounce',
  prey:'brown-rat black-rat house-mouse common-vole',hit:.16,stealth:.47})
assign('chow-chow',mouse,{family:'farm-dog',young:'puppy',speed:.61,dash:2.9,vision:6.1,alarm:2.2,
  food:'bowl',refuge:'porch barn shade tree',nursery:'porch barn',reach:.27,clearance:.28,social:2.5})
assign('pomeranian',mouse,{family:'farm-dog',young:'puppy',speed:.46,dash:2.4,vision:4.6,alarm:1.6,
  food:'bowl',refuge:'porch barn shade tree',nursery:'porch barn',reach:.16,clearance:.17,social:1.7})
assign('puppy',mouse,{family:'farm-dog',juvenile:true,mother:'farm-dog',adultFemale:'farm-dog',adultMale:'farm-dog',
  speed:.471,dash:1.87,vision:3.6,alarm:.63,food:'bowl',refuge:'barn shade',reach:.147,clearance:.156,social:1.52})
assign('black-cat white-cat calico-cat',mouse,{family:'domestic-cat',young:'kitten',speed:.504,dash:2.07,vision:5.47,alarm:.638,food:'bowl',
  clearance:.218,prey:burrowers+' black-rat '+lizards+' '+songbirds,refuge:'barn porch hedge wood',nursery:'barn shelter',attack:'pounce',reach:.168,hit:.112,stealth:.33})
const barnBird={...galliform,speed:.397,alarm:1.48,food:'grain fruit seed',refuge:'barn hedge',nursery:'nest barn'}
family(barnBird,'turkey','turkey-hen','turkey-poult',{speed:.295,dash:.855,air:0,escape:'hide',clearance:.086,reach:.083},[3,8])
assign('guinea-fowl',barnBird,{family:'guinea-fowl',young:'guinea-keet'})
assign('guinea-keet',barnBird,{family:'guinea-fowl',juvenile:true,mother:'guinea-fowl',adultMale:'guinea-fowl',adultFemale:'guinea-fowl',
  air:0,escape:'hide',speed:.254,dash:.71,clearance:.057,reach:.061})
assign('domestic-pigeon',bird,{food:'grain seed fruit',prey:'',social:1.36,nursery:'nest roof barn',refuge:'roof barn tree'})
assign('domestic-quail',barnBird,{speed:.275,dash:1.97,air:.54,reach:.079,clearance:.09})
assign('indian-peacock',barnBird,{family:'indian-peacock',sex:'m',speed:.583,reach:.27,clearance:.442})
assign('peahen',barnBird,{family:'indian-peacock',sex:'f',speed:.506,reach:.237,clearance:.294})
const pondFowl={...duck,food:'grain grass algae',alarm:.95,social:1.69,clearance:.21}
family(pondFowl,'domestic-drake','domestic-duck','duckling',
  {speed:.37,dash:.861,air:0,escape:'hide',clearance:.071,reach:.057,social:1.32},[3,9])
assign('runner-duck',pondFowl,{family:'domestic-drake',young:'duckling',speed:.556})
assign('muscovy-duck',pondFowl,{family:'muscovy-duck',speed:.489,reach:.271,clearance:.284})
assign('domestic-goose',pondFowl,{family:'domestic-goose',young:'gosling',reach:.301,clearance:.33})
assign('gosling',pondFowl,{family:'domestic-goose',juvenile:true,mother:'domestic-goose',adultMale:'domestic-goose',adultFemale:'domestic-goose',
  speed:.408,dash:1.08,air:0,escape:'hide',clearance:.09,reach:.072,social:1.71})

for(const key of regionalAnimalKeys) {
  if(!profiles[key]) throw new RangeError('Missing regional behaviour '+key)
  for(const prey of profiles[key].prey) if(!profiles[prey]||key===prey) throw new RangeError('Invalid prey '+prey)
}
export const wildlifeProfiles=Object.freeze(profiles)
