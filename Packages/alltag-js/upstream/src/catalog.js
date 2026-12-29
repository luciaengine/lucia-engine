import { workshopSpecs } from './garden/plans.js'
import { standSpecs } from './market/display.js'
import { streetSpecs } from './street/plans.js'
import { marketSpecs } from './market/plans.js'

// Width across X, height along Y, depth along Z. Nominal envelopes in metres.
// Slots are stable. A new finish or detail tier never changes the contact pattern.
// Core kinds only. src/plan.js appends the generated collections.
export const catalogue = {
  ...workshopSpecs,
  ...marketSpecs,
  ...standSpecs,
  ...streetSpecs,
  wheelbarrow: {family:'garden',size:[.66,.68,1.65],state:{lift:0,distance:0,load:0},
    measures:{radius:.19,axle:[0,.19,.56],feet:[.224,0,-.331],grip:[.266,.55,-.754],capacity:75}},
  spade: {family:'garden',size:[.224,1.19,.084],tool:true,measures:{socket:.235,shaftRadius:.017}},
  rake: {family:'garden',size:[.466,1.54,.12],tool:true,measures:{socket:.108,shaftRadius:.015}},
  wateringCan: {family:'garden',size:[.70,.418,.252],state:{tilt:0,fill:.5},
    measures:{radius:.121,base:.014,lip:.286,capacity:10,outlet:[.445,.313,0],
      panels:[{id:'gauge',at:[.0377,.14663,.1165],width:.052,height:.221,arcRadius:.12245,yaw:.313,rig:'vessel'}]}},
  crate: {family:'garden',size:[.52,.278,.356],state:{bottles:0},
    measures:{stackPitch:.272,grid:[5,3],pitch:[.09,.094],gripWidth:.146,capacity:15,
      panels:[{id:'returns',at:[0,.143,.17835],width:.238,height:.051},
        {id:'returns.back',at:[0,.143,-.17835],width:.238,height:.051,yaw:Math.PI}]}},
  foldingChair: {family:'garden',size:[.506,.838,.566],state:{fold:0},
    measures:{halfRail:.306,openAngle:.81,closedAngle:.134,foot:.014,seatDepth:.421}}
}
export const isTool=kind=>Object.hasOwn(catalogue,kind)&&!!catalogue[kind].tool

// Collection convention. src/collections/<slug>-plans.js exports `specs`, plain
// entries of one family, and pose(plan,state,api) like marketPose. The emitter
// src/collections/<slug>.js exports emit(builder,plan). tools/collections.mjs
// runs these checks before generating code and src/plan.js again on import.
export const families=Object.freeze(['garden','market','street'])
const word=/^[a-z][A-Za-z0-9]{0,47}$/
// readState gives these controls a non-unit range or a fixed meaning.
const reserved=['up','distance','bottles','steer']
const plain=v=>v!==null&&typeof v==='object'&&[Object.prototype,null].includes(Object.getPrototypeOf(v))
// JSON turns -0 into 0, which would break the plan round trip.
const real=v=>Number.isFinite(v)&&!Object.is(v,-0)
function named(key,what,at) {
  if (!word.test(key)||key in Object.prototype) throw new TypeError(at+': invalid '+what+' name '+key)
}
export function checkSlug(slug) {
  if (typeof slug!=='string'||slug.length>40||!/^[a-z][a-z0-9]*(-[a-z0-9]+)*$/.test(slug)||
    /-(plans|parts)$/.test(slug)||slug in Object.prototype) throw new TypeError('Invalid collection slug '+slug)
  return slug
}
/** Validates one collection against the kinds taken so far and returns its kinds in order. */
export function checkCollection(slug,{specs,pose}={},taken={}) {
  checkSlug(slug)
  if (!plain(specs)||typeof pose!=='function') throw new TypeError(slug+': export specs and pose(plan,state,api)')
  const list=Object.keys(specs),family=specs[list[0]]?.family
  if (!families.includes(family)) throw new TypeError(slug+': specs need entries of family garden, market or street')
  const folded=new Set(Object.keys(taken).map(kind=>kind.toLowerCase()))
  for (const kind of list) {
    const at=slug+'/'+kind
    named(kind,'kind',slug)
    if (folded.has(kind.toLowerCase())) throw new RangeError(at+': duplicate kind')
    folded.add(kind.toLowerCase())
    if (!plain(specs[kind])) throw new TypeError(at+': expected a plain catalogue entry')
    const {family:own,size,state={},measures={},...rest}=specs[kind]
    if (Object.keys(rest).length) throw new TypeError(at+': unsupported field '+Object.keys(rest)[0])
    if (own!==family) throw new TypeError(at+': every entry needs family '+family)
    if (!Array.isArray(size)||size.length!==3||!size.every(v=>real(v)&&v>0)) throw new TypeError(at+': size needs three positive metres')
    if (!plain(state)||!plain(measures)) throw new TypeError(at+': state and measures must be plain objects')
    for (const [key,v] of Object.entries(state)) {
      named(key,'control',at)
      if (reserved.includes(key)) throw new RangeError(at+': control name '+key+' is reserved')
      if (!real(v)||v<0||v>1) throw new RangeError(at+': control '+key+' needs a default from 0 to 1 (not -0)')
    }
    for (const [key,v] of Object.entries(measures)) {
      named(key,'measure',at)
      // Lettered faces, drawn by a graphics provider as on the core kinds.
      if (key==='panels') {
        if (!Array.isArray(v)||!v.length||!v.every(p=>plain(p)&&typeof p.id==='string'&&p.id&&Array.isArray(p.at)&&p.at.length===3&&
          p.at.every(real)&&real(p.width)&&p.width>0&&real(p.height)&&p.height>0)) throw new TypeError(at+': panels need an id, a position and a size')
        continue
      }
      if (!real(v)&&!(Array.isArray(v)&&(v.length===2||v.length===3)&&v.every(real))) {
        throw new TypeError(at+': measure '+key+' must be a finite number, pair or triple (not -0)')
      }
    }
  }
  return list
}
