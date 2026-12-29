// Shared by the offline sculptor and the allocation-free motion sampler.
// Anchor types describe anatomy; catalog keys describe the chosen breed.
const rows={
  equine:['bay','grey','draft','pony','foal','donkey','haflinger','friesian','mule','donkey-foal','pony-foal'],
  cattle:['holstein','fleck','highland','bull','buffalo','dairy-calf','swiss','angus','galloway','limousin','jersey','fleck-calf','highland-calf','buffalo-calf'],
  sheep:['sheep','wool-ram','lamb','heath','merino','blackhead','shorn'],
  goat:['dairy','billy','kid','pygmy','boer-goat','alpine-goat'],
  camelid:['alpaca','llama','alpaca-cria','llama-cria'],
  pig:['sow','boar','piglet','mangalica','vietnamese','miniature-pig'],
}
const juvenile=new Set(['foal','donkey-foal','pony-foal','dairy-calf','fleck-calf','highland-calf','buffalo-calf','lamb','kid','piglet','alpaca-cria','llama-cria'])
const portraits={
  haflinger:'draft',friesian:'bay',mule:'donkey','donkey-foal':'donkey','pony-foal':'foal',
  swiss:'bull',angus:'bull',galloway:'bull',limousin:'bull',jersey:'bull',
  'fleck-calf':'dairy-calf','highland-calf':'highland','buffalo-calf':'buffalo',
  heath:'sheep',merino:'sheep',blackhead:'sheep',shorn:'sheep',
  pygmy:'billy','boer-goat':'dairy','alpine-goat':'dairy',
  mangalica:'sow',vietnamese:'boar','miniature-pig':'sow','alpaca-cria':'alpaca','llama-cria':'llama',
}
const traits=new Map()
for(const [family,types] of Object.entries(rows))for(const type of types)
  traits.set(type,Object.freeze({family,young:juvenile.has(type),portrait:portraits[type]??type}))
const other=Object.freeze({family:'wild',young:false})
export const hoofBreed=type=>traits.get(type)??other

// Reuse the same optical family for the close coat and silhouette hairs.
export function hoofCoat({key,anchors:m}){
  const family=m.family??hoofBreed(m.type).family
  if(m.type==='shorn')return 'short'
  if(family==='sheep'||family==='camelid'||m.type==='mangalica')return 'fleece'
  if(family==='pig'&&key!=='wild-boar'&&key!=='boar-piglet')return 'hide'
  if(family==='equine'||family==='cattle'&&!['highland','highland-calf','galloway'].includes(m.type))return 'short'
  return 'fur'
}

// The pose solver and headless simulation must agree on head elevation.
export const nursingPitch=(height,neck,muzzle)=>Math.max(.093,Math.min(.762,.567+1.04*height/(neck+muzzle)))

export const farmStockKeys=Object.freeze([
  'haflinger','friesian','mule','donkey-foal','pony-foal',
  'brown-swiss','angus','galloway','limousin','jersey','simmental-calf','highland-calf','buffalo-calf',
  'heath-sheep','merino','blackhead-sheep','shorn-sheep','pygmy-goat','boer-goat','alpine-goat',
  'mangalica','vietnamese-pig','miniature-pig','alpaca-cria','llama-cria',
])
