import { cargoLevel } from './garden/tray.js'
import { workshopPose, hosePlan } from './garden/plans.js'
import { standSpecs,standPose } from './market/display.js'
import { streetPose } from './street/plans.js'
import { marketPose } from './market/plans.js'
import { catalogue as core, isTool, checkCollection } from './catalog.js'
import collections from './generated/plans.js'
import { X,Y,Z,O, add, cross, dir, point, unit, hinge, compose, identity, checkFrame, sample, number, vector, inverseDir } from './math.js'
export { toMatrix } from './math.js'

// Generated collections follow the core kinds in slug order. Each is checked
// on import, so a clash or a malformed entry fails loudly instead of loading.
const catalogue={...core},owners={}
for (const [slug,entry] of Object.entries(collections)) {
  for (const kind of checkCollection(slug,entry,catalogue)) {
    catalogue[kind]=entry.specs[kind]
    owners[kind]=slug
  }
}
export const kinds=Object.freeze(Object.keys(catalogue))
export const familyOf=kind=>Object.hasOwn(catalogue,kind)?catalogue[kind].family:undefined
/** Slug of the collection that supplies a kind, undefined for a core kind. */
export const collectionOf=kind=>Object.hasOwn(owners,kind)?owners[kind]:undefined

export const weinstrasse = Object.freeze({region:'Südliche Weinstraße',year:1981,
  finishes:Object.freeze(['pine','oxblood','sea','butter']),construction:'riveted'})
// Hosts may supply a dated regional catalogue. No remote lookup or implicit
// substitution occurs when a collection omits an object.
export function availableKinds(style=weinstrasse) {
  const {region=weinstrasse.region,year=weinstrasse.year,kinds:allow,availability={}}=style
  number(year,'year',1800,2200)
  if (!Number.isInteger(year)) throw new RangeError('Invalid year: expected an integer in [1800, 2200]')
  return kinds.filter(kind=>{
    const rule=availability[kind]
    return (!allow||allow.includes(kind))&&rule!==false&&
      (rule?.from===undefined||year>=rule.from)&&(rule?.until===undefined||year<=rule.until)&&
      (!rule?.regions||rule.regions.includes(region))
  })
}
const defaults = { seed:1981, up:Y }
const ranges={distance:[-1e6,1e6],bottles:[0,15],steer:[-.8,.8]}
export function readState(plan,patch={}) {
  if(!familyOf(plan.kind)) throw new TypeError('Unknown object')
  const schema=catalogue[plan.kind].state??{}
  const values={...schema,up:[...Y]}
  for (const [k,v] of Object.entries({...plan.state,...patch})) {
    if (k!=='up'&&!Object.hasOwn(schema,k)) throw new TypeError(plan.kind+' has no control '+k)
    if (k==='up') {
      values.up=unit(vector(v,'up'))
      if (values.up[1]<.5) throw new RangeError('Gravity must be within 60° of local Y')
    } else {
      values[k]=number(v,k,...(plan.kind==='scale'&&k==='load'?[0,plan.measures.capacity]:ranges[k]||[0,1]))
      if (k==='bottles'&&!Number.isInteger(v)) throw new RangeError('Invalid bottles: expected a whole number in [0, 15]')
    }
  }
  return values
}
const rangesOf=kind=>collections[collectionOf(kind)]?.adjust?.[kind]
// Kinds with adjust ranges accept their own dimensions. The collection's fit
// checks how they combine and derives the nominal size.
function adjustPlan(plan,patch={}) {
  const ranges=rangesOf(plan.kind)??{}
  for (const [key,value] of Object.entries(patch)) {
    if (!Object.hasOwn(ranges,key)) throw new TypeError(plan.kind+' has no adjustable measure '+key)
    plan.measures[key]=number(value,key,...ranges[key])
  }
  collections[collectionOf(plan.kind)]?.fit?.(plan)
  return plan
}
export function planObject(kind,options={}) {
  const family=familyOf(kind)
  if (!family) throw new RangeError('Unknown object '+kind)
  const spec=catalogue[kind]
  const seed=number(options.seed??defaults.seed,'seed',0,4294967295)
  if (!Number.isInteger(seed)) throw new RangeError('Invalid seed: expected an integer in [0, 4294967295]')
  const id=options.id??kind+'-'+seed
  if (typeof id!=='string'||!id) throw new TypeError('Expected a non-empty id')
  if (options.wear!==undefined) number(options.wear,'wear',0,1)
  if (options.repaired!==undefined&&typeof options.repaired!=='boolean') throw new TypeError('Expected a repair flag')
  const style={...weinstrasse,...options.style}
  const year=number(style.year,'year',1800,2200)
  if (!Number.isInteger(year)) throw new RangeError('Invalid year: expected an integer in [1800, 2200]')
  if (typeof style.region!=='string'||!style.region.trim()||!Array.isArray(style.finishes)||!style.finishes.length) throw new RangeError('Invalid style')
  if (!availableKinds(style).includes(kind)) throw new RangeError('Kind unavailable for this collection')
  const tint=options.finish??style.finishes[Math.floor(sample(seed,kind,'paint')*style.finishes.length)]
  const finish=typeof tint==='string'?tint.toLowerCase():tint
  if (typeof finish!=='string'||!(/^(pine|oxblood|sea|butter|sage|ivory|ink|#[0-9a-f]{6})$/i.test(finish))||
    !['riveted','welded'].includes(style.construction)) throw new TypeError('Unknown finish or construction')
  const plan={revision:1,kind,family,id,seed,size:[...spec.size],measures:structuredClone(spec.measures??{}),
    style:{region:style.region,year,finish,construction:style.construction,
      wear:number(options.wear??.26+.5*sample(seed,kind,'wear'),'wear',0,1),
      repaired:options.repaired===undefined?sample(seed,kind,'repair')<.23:!!options.repaired},
    state:{...spec.state,up:[...defaults.up]}}
  if (kind==='hose') hosePlan(plan,options.path)
  if (options.measures!==undefined) adjustPlan(plan,options.measures)
  plan.state=readState(plan,options.state)
  return plan
}

function assertHeader(plan) {
  if (plan?.revision!==1||!familyOf(plan.kind)||plan.family!==familyOf(plan.kind)) throw new TypeError('Unknown object plan or revision')
  if (typeof plan.id!=='string'||!plan.id||!Number.isInteger(plan.seed)||plan.seed<0||plan.seed>4294967295||
    !plan.style||!plan.measures||!plan.state||!Object.hasOwn(plan.state,'up')||
    !vector(plan.size,'size').every(v=>v>0)) throw new TypeError('Incomplete object plan')
  return plan
}

/** Validate a restored plan before feeding it to a renderer or a survey. */
export function checkPlan(plan) {
  assertHeader(plan)
  const spec=catalogue[plan.kind]
  const {style,state,measures}=plan
  if(typeof style.region!=='string'||!Number.isInteger(style.year)||typeof style.repaired!=='boolean'||
    !['riveted','welded'].includes(style.construction)||typeof style.finish!=='string'||
    !/^(pine|oxblood|sea|butter|sage|ivory|ink|#[0-9a-f]{6})$/i.test(style.finish))throw new TypeError('Invalid plan style')
  number(style.wear,'wear',0,1)
  for(const key of Object.keys(spec.state??{})) {
    if(!Object.hasOwn(state,key))throw new TypeError('Missing control '+key)
  }
  readState(plan)
  for(const [key,base] of Object.entries(spec.measures??{})) {
    if(key==='panels')continue
    const v=measures[key]
    if(typeof base==='number'&&!Number.isFinite(v)) throw new TypeError('Invalid measure '+key)
    if(Array.isArray(base)&&(!Array.isArray(v)||v.length!==base.length||!v.every(Number.isFinite))) {
      throw new TypeError('Invalid measure '+key)
    }
  }
  const ranges=rangesOf(plan.kind)
  if (ranges) {
    const fresh={kind:plan.kind,size:[...plan.size],measures:structuredClone(measures)}
    adjustPlan(fresh,Object.fromEntries(Object.keys(ranges).map(key=>[key,measures[key]])))
    if (fresh.size.some((v,i)=>Math.abs(v-plan.size[i])>1e-6)) throw new RangeError('Size does not match the measures')
  }
  if(measures.panels!==undefined) {
    if(!Array.isArray(measures.panels))throw new TypeError('Invalid panels')
    for(const panel of measures.panels) {
      vector(panel.at,'panel location')
      number(panel.width,'width',.0001)
      number(panel.height,'height',.0001)
      if(panel.arcRadius!==undefined)number(panel.arcRadius,'radius',panel.width/(2*Math.PI))
      if(panel.yaw!==undefined)number(panel.yaw,'yaw')
    }
  }
  if (plan.kind==='hose') hosePlan({...plan,measures:{...measures}},measures.path??[])
  if (plan.kind==='crate'&&measures.capacity!==15) throw new RangeError('Invalid crate capacity')
  return plan
}

// All transform-bearing data comes from the same hinges as the visible model.
// A frame supplied here maps local survey metres into a host or planetary frame.
export function describeObject(plan,patch={},frame=identity) {
  assertHeader(plan)
  checkFrame(frame)
  const state=readState(plan,patch), {kind,measures:m,size}=plan
  const rigs={fixed:{origin:[...O],x:[...X],y:[...Y],z:[...Z]}}, anchors=[], contacts=[], surfaces=[], collision=[], spaces=[]
  const result={state,rigs,anchors,contacts,surfaces,collision,spaces}
  const basis=rig=>compose(frame,rigs[rig])
  const locate=(id,p,rig='fixed',direction=Z,up=Y)=>{
    const f=basis(rig)
    const forward=unit(dir(f,direction))
    let side=cross(dir(f,up),forward)
    if (Math.hypot(...side)<1e-6) side=cross(dir(f,Z),forward)
    if (Math.hypot(...side)<1e-6) side=cross(dir(f,X),forward)
    return {id,rig,position:point(f,p),direction:forward,up:unit(cross(forward,side))}
  }
  function anchor(id,role,p,rig,direction,up) { anchors.push({...locate(id,p,rig,direction,up),role}) }
  function contact(id,p,rig='fixed',radius=.018,active=true,role='ground',direction=Z,up=Y) {
    contacts.push({...locate(id,p,rig,direction,up),radius,active,role})
  }
  function four(x,z,rig='fixed',y=0) {
    for (const i of [-1,1]) for (const j of [-1,1]) contact('foot.'+i+'.'+j,[i*x,y,j*z],rig)
  }
  function box(id,center,extent,rig='fixed',list=collision) {
    list.push({...locate(id,center,rig),size:[...extent]})
  }
  function surface(id,center,extent,rig='fixed') {
    surfaces.push({...locate(id,center,rig),size:extent})
  }
  function access(depth=.66,width=Math.max(.56,size[0]),rig='fixed') {
    box('operate',[0,.52,(size[2]+depth)/2],[width,1.04,depth],rig,spaces)
  }
  const both=[-1,1]
  const api={result,rigs,anchor,contact,four,box,surface,access,spaces}
  const slug=collectionOf(kind)
  if (slug) collections[slug].pose(plan,state,api)
  else if (plan.family==='street') streetPose(plan,state,api)
  else if (Object.hasOwn(standSpecs,kind)) standPose(plan,state,api)
  else if (plan.family==='market') marketPose(plan,state,api)
  else if (kind==='wheelbarrow') {
    const a=add(m.axle,[0,0,state.distance])
    rigs.frame=hinge(X,state.lift*.32,m.axle,a)
    rigs.cargo=rigs.frame
    result.cargo=cargoLevel(state.load*m.capacity)
    rigs.wheel=hinge(X,state.distance/m.radius,m.axle,a)
    rigs.travel=hinge(Y,0,O,[0,0,state.distance])
    contact('tyre',[0,0,m.axle[2]],'travel',.043)
    anchor('axle','joint',m.axle,'frame',X)
    for (const s of both) {
      contact('skid.'+s,[s*m.feet[0],0,m.feet[2]],'frame',.024,state.lift===0)
      anchor('grip.'+s,'hand',[s*m.grip[0],m.grip[1],m.grip[2]],'frame',[0,.16,-.987117])
    }
    if(!state.load) surface('tray',[0,.339,.022],[.388,.482],'frame')
    else anchor('load','cargo',[0,.339+result.cargo.depth+result.cargo.heap,.04],'cargo',Y,Z)
    box('basin',[0,.485,.08],[.66,.35,.98],'frame')
    box('tyre',[0,m.radius,.56],[.103,.38,.38],'travel')
    for (const s of both) box('shaft.'+s,[s*.23,.426,-.487],[.12,.32,.704],'frame')
    box('operator',[0,.68,-1.115],[.69,1.36,.63],'frame',spaces)
    box('hoist',[0,.565,-.38],[.67,1.13,1.17],'travel',spaces)
    result.wheelAngle=state.distance/m.radius
  } else if (isTool(kind)) {
    const h=size[1]
    anchor('grip','hand',[0,h-.19,0],'fixed',Y,Z)
    anchor('eye','mount',[0,h-.046,0],'fixed',Z)
    anchor('rest','support',[0,h-.006,-m.shaftRadius])
    const mount=plan.attachment?.mode
    contact('edge',[0,0,kind==='rake'?.075:kind==='hoe'?.121:kind==='spade'||kind==='shovel'?.017:0],'fixed',.006,mount!=='hung')
    if (mount==='hung') contact('hook',[0,h-.046,0],'fixed',.005,true,'hook',Y,Z)
    if (mount==='leaning') contact('wall',[0,h-.006,-m.shaftRadius],'fixed',.013,true,'wall',Y,Z)
    box('shaft',[0,(m.socket+h)/2,0],[.038,h-m.socket,.038])
    box('head',[0,m.socket/2,kind==='rake'?.04:kind==='hoe'?.061:0],[size[0],m.socket,size[2]])
    access(.45,.4)
  } else if (kind==='wateringCan') {
    const turn=-state.tilt*1.16
    const base=[m.radius+.001,0,0]
    // Lift before tilting so that neither the rose nor its flange can
    // enter the ground. The position is a pure function of the pose.
    const rise=.342*Math.sin(state.tilt*Math.PI*.5)
    rigs.vessel=hinge(Z,turn,base,add(base,[0,rise,0]))
    for (const s of both) {
      contact('rim.'+s,[s*(m.radius+.001),0,0],'vessel',.009,!state.tilt)
      contact('base.'+s,[0,0,s*(m.radius+.001)],'vessel',.009,!state.tilt)
    }
    anchor('bail','hand',[0,.405,0],'vessel',X)
    anchor('side','hand',[-.209,.162,0],'vessel',Y,X)
    anchor('rose','outlet',m.outlet,'vessel',[.8,.6,0],[-.6,.8,0])
    anchor('mouth','fill',[0,m.lip,0],'vessel',Y,Z)
    box('can',[0,.211,0],[.253,.422,.253],'vessel')
    box('spout',[.289,.197,0],[.39,.336,.097],'vessel')
    box('handle',[-.17,.169,0],[.113,.22,.038],'vessel')
    box('pour',[.29,.43,0],[.6,.86,.33],'vessel',spaces)
    const vertical=inverseDir(rigs.vessel,state.up)
    result.water=waterPlane(m,state.fill,vertical)
    const water=result.water
    // Pressure head relative to the centre of the rose. A host may drain
    // gradually while the open mouth independently limits the free surface.
    const [x,y,z]=m.outlet
    const outletLevel=x*vertical[0]+(y-m.base)*vertical[1]+z*vertical[2]
    water.outletHead=water.litres>0?Math.max(0,water.level-outletLevel):0
  } else if (kind==='crate') {
    rigs.returns=rigs.fixed
    four(.23,.144)
    for (const s of both) anchor('handle.'+s,'hand',[s*.251,.245,0],'fixed',Z)
    const stackable=state.bottles===0
    if (stackable) {
      surface('rim',[0,m.stackPitch,0],[size[0],size[2]])
      anchor('register','stack',[0,m.stackPitch,0])
    }
    surface('floor',[0,.033,0],[.472,.312])
    for (let n=0;n<m.capacity;n++) {
      const p=[(n%5-2)*m.pitch[0],.033,(Math.floor(n/5)-1)*m.pitch[1]]
      anchor('cell.'+n,'cargo',p)
    }
    box('box',[0,.139,0],size)
    if (!stackable) box('necks',[0,.294,0],[.43,.112,.265])
    box('carry',[0,.255,0],[.83,.26,.38],'fixed',spaces)
  } else if (kind==='foldingChair') {
    const t=state.fold, angle=m.openAngle+(m.closedAngle-m.openAngle)*t
    const h=m.halfRail*Math.cos(angle), d=m.halfRail*Math.sin(angle)
    const pivot=[0,h+m.foot,0], rear=[0,2*h+m.foot,-d]
    rigs.outer=hinge(X,-angle,O,pivot)
    rigs.inner=hinge(X,angle,O,pivot)
    rigs.back=hinge(X,-.213-.07*t,O,rear)
    rigs.seat=hinge(X,-t*1.52,O,rear)
    for (const s of both) {
      contact('front.'+s,[s*.236,0,d])
      contact('rear.'+s,[s*.207,0,-d])
      anchor('pivot.'+s,'joint',[s*.222,0,0],'outer',X)
    }
    for (const rig of ['inner','outer']) {
      const x=rig==='inner'?.207:.236
      for (const s of both) box(rig+'.'+s,[s*x,0,0],[.026,.628,.026],rig)
    }
    box('seat',[0,.024,.225],[.395,.031,m.seatDepth],'seat')
    box('back',[0,.223,0],[.488,.392,.04],'back')
    anchor('hinge','joint',O,'seat',X)
    anchor('carry','hand',[0,.353,0],'back',X)
    if (t===0) {
      surface('seat',[0,.04,.225],[.395,m.seatDepth],'seat')
      anchor('sit','seat',[0,.04,.225],'seat')
    }
    box('fold',[0,.55,0],[.53,1.1,.64],'fixed',spaces)
    access(.58)
  } else workshopPose(plan,state,api)
  if (kind==='bucket') result.water=waterPlane(m,state.fill,state.up)
  if (result.water) {
    const {up,radius,taper}=result.water,h=m.lip-m.base
    const d=Math.hypot(up[0],up[2])
    const outward=d>1e-8?[-up[0]/d,0,-up[2]/d]:X
    anchor('low-rim','spill',add([0,m.lip,0],outward.map(v=>v*(radius+taper*h))),
      kind==='bucket'?'fixed':'vessel',outward,Y)
  }
  if (collision.length===0) box('envelope',[0,size[1]/2,0],size)
  return result
}

// Intersect a free surface with the inside wall of a cylinder or a tapered
// bucket. At each normalised strip u, integrate (r + taper * y)^2 up to
// the clipped liquid height. A brim spill is independent of the spout.
export function waterPlane(m,fill,up) {
  number(fill,'fill',0,1)
  up=unit(vector(up,'up'))
  const radius=m.radius-.001, depth=m.lip-m.base
  const top=(m.topRadius??m.radius)-.001,taper=(top-radius)/depth
  if (!(radius>0&&top>0&&depth>0&&m.capacity>0)) throw new RangeError('Invalid vessel dimensions')
  const slope=Math.hypot(up[0],up[2]), factor=slope*radius
  const cap=up[1]*depth
  const base={up,radius,taper,base:m.base}
  const quantity=fill*m.capacity
  if (cap<1e-5||!quantity) return {...base,level:-factor,litres:0,overflow:quantity}
  const section=h=>1000*Math.PI*h*(radius*radius+h*taper*(radius+taper*h/3))
  const volume=level=>{
    if (factor<1e-8) return section(Math.min(depth,Math.max(0,level/up[1])))
    let sum=0,area=0
    for (let i=0;i<64;i++) {
      const u=(i+.5)/32-1,w=Math.sqrt(1-u*u)
      const g=up[1]+u*slope*taper,y=(level-factor*u)/g
      const part=section(Math.min(depth,Math.max(0,y)))
      sum+=w*(g>=0?part:section(depth)-part)
      area+=w
    }
    return sum/area
  }
  let lo=-factor,hi=cap-slope*top
  const limit=volume(hi)
  if (quantity>=limit) return {...base,level:hi,litres:limit,overflow:quantity-limit}
  for (let i=0;i<26;i++) {
    const mid=(lo+hi)/2
    if (volume(mid)<quantity) lo=mid
    else hi=mid
  }
  return {...base,level:hi,litres:quantity,overflow:0}
}
