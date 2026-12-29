import {allium} from './kitchen-alliums.js'
import {rootCrop} from './kitchen-roots.js'
import {brassica} from './kitchen-brassicas.js'

// Height, planting pitch, crown clearance, flexibility and detail distances
// are independent. Compact rosettes leave the close tier earlier than stalks.
const bulbs={
  onion:['Onion',.49,.216,.106,.161,1.43,3.54,0x458673,0xc1aa59],
  leek:['Leek',.68,.288,.137,.127,1.78,4.27,0x3f7862,0xaeba69],
  garlic:['Garlic',.73,.254,.109,.173,1.69,3.85,0x568750,0xab9d55],
  chives:['Chives',.377,.271,.134,.247,1.25,3.35,0x48844b,0xaba954]
}
const turnips={
  turnip:['May turnip',.32,.292,.126,.183,1.61,3.74,0x539539,0xa5ad5d],
  swede:['Swede',.476,.44,.224,.141,2.1,4.34,0x537b63,0x96a151],
  fodderBeet:['Fodder beet',.594,.482,.191,.157,2.12,5.02,0x4d8436,0xb29953],
  radish:['White radish',.368,.278,.102,.177,1.63,3.72,0x609638,0x9ca640],
  gardenRadish:['Garden radish',.174,.143,.067,.201,1.15,2.81,0x5c8e32,0xb2ac57]
}
const heritage={
  skirret:['Skirret',.61,.408,.182,.198,1.95,4.61,0x3c7c34,0x9d9446],
  parsnip:['Parsnip',.461,.344,.133,.206,1.84,4.07,0x57933d,0xb7a149],
  salsify:['Black salsify',.449,.25,.088,.198,1.52,3.84,0x447f42,0x9da150],
  horseradish:['Horseradish',.72,.572,.267,.195,2.15,5.29,0x4a8532,0x96a84b]
}
const cole={
  savoy:['Savoy cabbage',.36,.66,.42,.074,2.33,5.08,0x51814a,0x90a653],
  kale:['Curly kale',.685,.618,.328,.151,2.42,5.48,0x34604b,0x748e51],
  redCabbage:['Red cabbage',.348,.596,.385,.069,2.3,4.96,0x644364,0x814966],
  kohlrabi:['Kohlrabi',.426,.434,.23,.139,1.91,4.5,0x578773,0xa3af54],
  brusselsSprouts:['Brussels sprouts',.88,.716,.36,.113,2.53,5.87,0x537f61,0x91a35c],
  cauliflower:['Cauliflower',.351,.642,.403,.126,2.24,5.1,0x548166,0xadba65]
}

export function kitchenProfiles(edible){
  const entries={}
  for(const [bed,group] of Object.entries({bulbBed:bulbs,turnipBed:turnips,heritageRoots:heritage,brassicas:cole})){
    for(const [kind,[label,...numbers]] of Object.entries(group)){
      entries[kind]=edible(label,bed,...numbers,{
        kitchen:true,gardenLeaf:group!==bulbs,
        harvest:group===cole||kind==='chives'?'head':'lift',blooms:false,
        leafLoad:group===bulbs?.16:group===cole?.27:.36
      })
    }
  }
  return entries
}

export function kitchenShape(kind,b,rng,h,variant,compact,underground){
  if(Object.hasOwn(bulbs,kind))allium(kind,b,rng,h,variant,compact,underground)
  else if(Object.hasOwn(cole,kind))brassica(kind,b,rng,h,variant,compact)
  else rootCrop(kind,b,rng,h,variant,compact,underground)
}
