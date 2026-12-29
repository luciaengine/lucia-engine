import { Assembly, random, vec, xyz } from './geometry.js'
import { face } from '../paths/strip.js'

const sides=[-1,1]
const roof=.2, paving=.08, bed=.14, rim=.245
const stone=0xb3a38b, sandstone=0xc5b69a, sill=0x938776

// Two independent grades. S follows the road, T points to its right.
// The channel may cross obliquely without twisting the road cross section.
function survey(points,o,ground) {
  function number(key,fallback,min,max) {
    const n=o[key]===undefined?fallback:o[key]
    if(n===undefined)return n
    if(!Number.isFinite(n)||n<min||n>max)throw new RangeError('Choose '+key+' between '+min+' and '+max+'.')
    return n
  }
  const [a,b]=points, length=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||length<2.4-1e-7||length>12+1e-7)
    throw new RangeError('Use two road points between 2.4 and 12 m apart for a box culvert.')
  const {inlet='left',paving:paved=true}=o
  if(!['left','right'].includes(inlet))throw new RangeError('Choose left or right for the inlet.')
  if(typeof paved!=='boolean')throw new TypeError('Choose true or false for paving.')
  const width=number('width',3.7,.8,8), half=width/2, L=length/2
  const clearSpan=number('clearSpan',1.45,.4,4), minHeight=number('clearHeight',1.05,.35,3.5)
  const wing=number('wingLength',1,0,2.4)
  if(wing>0&&wing<.15)throw new RangeError('Use wings of at least 0.15 m or set wingLength to zero.')
  const skew=number('skew',0,-60,60), shear=Math.tan(skew*Math.PI/180), stretch=Math.hypot(1,shear)
  const barrel=half+rim, mouth=barrel+wing, direction=inlet==='left'?1:-1
  const gap=clearSpan*stretch/2
  if(gap+Math.abs(shear)*barrel>L-.28+1e-8)
    throw new RangeError('Leave 28 cm of bank at each side. Lengthen the road or reduce clearSpan or skew.')
  const X=vec((b.x-a.x)/length,0,(b.z-a.z)/length), Z=vec(-X.z,0,X.x)
  const center=vec((a.x+b.x)/2,0,(a.z+b.z)/2)
  const at=(s,t,y)=>center.clone().addScaledVector(X,s).addScaledVector(Z,t).setY(y)
  const endY=(s,key)=>{
    if(o[key]!==undefined)return number(key,0,-1e5,1e5)
    return Math.max(...[-half,0,half].map(t=>{
      const p=at(s,t,0)
      return ground(p.x,p.z)
    }))+.08
  }
  const start=endY(-L,'startY'),end=endY(L,'endY'), grade=(end-start)/length
  if(Math.abs(grade)>.3+1e-8)throw new RangeError('Keep the road grade within 30%.')
  const road=s=>start+(s+L)*grade, soffit=s=>road(s)-paving-roof
  // Invert elevations refer to the open ends of the aprons, not the
  // centre of the structure. A pin at either end keeps the prescribed fall.
  const run=2*mouth*stretch
  const both=o.inletY!==undefined&&o.outletY!==undefined
  if(both&&o.fall!==undefined)throw new RangeError('Specify both channel elevations or one elevation and a fall.')
  const inletY=number('inletY',undefined,-1e5,1e5)
  const outletY=number('outletY',undefined,-1e5,1e5)
  const fall=both?(inletY-outletY)/run:number('fall',.012,0,.2)
  if(fall<0||fall>.2+1e-9)throw new RangeError('The channel must fall towards the outlet with a grade from 0 to 20%.')
  const drop=t=>fall*stretch*(mouth+direction*t)
  const corners=sides.flatMap(i=>sides.map(j=>[i*gap+shear*j*barrel,j*barrel]))
  const limit=Math.min(...corners.map(([s,t])=>soffit(s)+drop(t)))
  const high=inletY??(outletY!==undefined ? outletY+fall*run : limit-minHeight)
  const invert=t=>high-drop(t), clearHeight=limit-high
  if(clearHeight<minHeight-1e-8||clearHeight>4.5||invert(direction*mouth)-bed< -1e5||
      Math.max(start,end)+.2>1e5)throw new RangeError('Check the channel elevations, clearHeight and road levels.')
  // Limit the flare of the aprons, so the flanks cannot span the next road.
  const flare=Math.min(.48*wing,L-gap-Math.abs(shear)*barrel-.25)
  const edge=t=>gap+(wing?Math.max(0,Math.abs(t)-barrel)*flare/wing:0)
  return {length,L,width,half,barrel,mouth,wing,skew,shear,stretch,inlet,direction,
    clearSpan,clearHeight,paved,run,fall,X,Z,at,road,soffit,invert,edge}
}

// A prism cut at two channel stations. Its four corners can have different
// elevations. Winding, normals and UV lengths follow the actual cut faces.
function block(model,role,color,at,footprint,base,top,info={}) {
  const ring=level=>footprint.map(([s,t])=>at(s,t,level(s,t)))
  const lo=ring(base),hi=ring(top)
  const mid=(i,j)=>xyz(hi[i].clone().lerp(hi[j],.5))
  const tone=.9+.18*random(model.plan.seed^Math.imul(model.plan.parts.length+1,9013))
  const data={from:mid(0,3),to:mid(1,2),...info}
  return model.add(role,'stone',color,data,batch=>{
    const quad=(a,b,c,d,shade)=>face(batch,a,b,c,d,a.distanceTo(b),a.distanceTo(d),tone*shade)
    quad(hi[0],hi[3],hi[2],hi[1],1)
    quad(...lo,.65)
    for(let i=0;i<4;i++){
      const j=(i+1)%4
      quad(hi[i],hi[j],lo[j],lo[i],i%2?.84:.93)
    }
  })
}

const strip=(left,right,t0,t1)=>[[left(t0),t0],[right(t0),t0],[right(t1),t1],[left(t1),t1]]
const rect=(a,b,c,d)=>strip(()=>a,()=>b,c,d)
const mix=(a,b,x)=>a+(b-a)*x

// Running bond on the two exposed headwalls. A single solid jamb behind
// each return keeps the channel open all the way through both portals.
function jambs(model,f,side) {
  const {at,L,half,barrel,shear,edge,soffit,invert,clearHeight}=f
  const bore=t=>shear*t+side*edge(t)
  const cut=r=>t=>mix(bore(t),side*L,r)
  const span=(a,b,t0,t1)=>side<0?strip(cut(b),cut(a),t0,t1):strip(cut(a),cut(b),t0,t1)
  const base=(s,t)=>Math.min(invert(t)-bed,soffit(s)-.25)
  const jamb=block(model,'jamb',sill,at,span(0,1,-half,half),base,soffit,{side})
  const s=bore(0)+side*.135
  model.plan.footings.push({id:jamb.id,position:xyz(at(s,0,invert(0))),embed:invert(0)-base(s,0)})
  for(const end of sides){
    const t0=end<0?-barrel:half,t1=end<0?-half:barrel
    const n=model.full?Math.ceil(clearHeight/.26):1
    const m=model.full?Math.max(1,Math.round((L-bore(end*barrel)*side)/.59)):1
    const level=i=>(s,t)=>mix(base(s,t),soffit(s),i/n)
    for(let i=0;i<n;i++){
      const offset=i%2?.5:0
      for(let j=0;j<m+offset;j++){
        const a=Math.max(0,(j-offset)/m),b=Math.min(1,(j+1-offset)/m)
        block(model,'headwall',stone,at,span(a,b,t0,t1),level(i),level(i+1),{side,end,course:i})
      }
    }
  }
}

function wings(model,f,end,side) {
  const {at,wing,barrel,mouth,shear,edge,invert,road}=f
  const inner=t=>t*shear+side*edge(t), outer=t=>inner(t)+side*.235
  const footprint=side<0?strip(outer,inner,end<0?-mouth:barrel,end<0?-barrel:mouth):
    strip(inner,outer,end<0?-mouth:barrel,end<0?-barrel:mouth)
  const base=(s,t)=>invert(t)-bed
  const rise=(s,t)=>mix(road(s)-.02,invert(t)+.24,(Math.abs(t)-barrel)/wing)
  block(model,'wing-wall',stone,at,footprint,base,rise,{side,end})
  block(model,'wing-cap',sandstone,at,footprint,rise,(s,t)=>rise(s,t)+.098,{side,end})
}

export function buildCulvert(kind,points,options={},heightAt=()=>0,site) {
  const f=survey(points,options,heightAt)
  const {at,length,L,width,half,barrel,mouth,wing,skew,shear,stretch,clearSpan,clearHeight,paved,
    inlet,direction,run,fall,X,Z,road,soffit,invert,edge}=f
  const xyzRing=(footprint,level)=>footprint.map(([s,t])=>xyz(at(s,t,level(s,t))))
  const lower=(s,t)=>invert(t),base=(s,t)=>invert(t)-bed
  const deckLine=sides.map(i=>xyz(at(i*L,0,road(i*L))))
  const deckPanels=[{role:'carriageway',points:xyzRing(rect(-L,L,-half,half),road),below:paving}]
  const left=t=>t*shear-edge(t),right=t=>t*shear+edge(t)
  const bore=strip(left,right,-barrel,barrel)
  const stations=wing?[-mouth,-barrel,barrel,mouth]:[-barrel,barrel]
  const sections=stations.map(t=>{
    const center=xyz(at(t*shear,t,invert(t)))
    return {station:(t+mouth)*stretch,center,invert:{...center},across:xyz(X),width:2*edge(t)}
  })
  const plan={kind,length,width,anchors:points,closed:false,seed:options.seed??7,detail:options.detail??'full',
    parts:[],footings:[],surfaces:[],passages:[],
    connectors:deckLine.map((position,i)=>({id:i?'end':'start',position,direction:xyz(X.clone().multiplyScalar(i?1:-1)),width})),
    culvert:{width,clearSpan,clearHeight,skew,wingLength:wing,paving:paved,deckLine,deckPanels,
      soffit:[xyzRing(bore,soffit)],cover:[{points:xyzRing(rect(-L,L,-barrel,barrel),road)}],
      sections,inlet,grade:fall,fall:fall*run,bedThickness:bed}}
  const model=new Assembly(plan)
  for(let i=1;i<stations.length;i++){
    const footprint=strip(left,right,stations[i-1],stations[i])
    const part=block(model,'channel-bed',sill,at,footprint,base,lower)
    plan.surfaces.push({id:part.id,role:'channel-floor',points:xyzRing(footprint,lower),below:bed})
  }
  for(const side of sides)jambs(model,f,side)
  const axis=Z.clone().addScaledVector(X,shear).normalize()
  for(const end of sides){
    const t=end*barrel,k=end*mouth
    const id=end===direction?'outlet':'inlet'
    const dir=xyz(axis.clone().multiplyScalar(end))
    plan.connectors.push({id,position:xyz(at(k*shear,k,invert(k))),direction:dir,width:clearSpan})
    const portal=[left(t),right(t)]
    const opening=[...portal.map(s=>xyz(at(s,t,invert(t)))),...portal.reverse().map(s=>xyz(at(s,t,soffit(s))))]
    plan.passages.push({id,width:clearSpan,height:Math.min(...opening.slice(2).map(p=>p.y-invert(t))),
      station:(t+mouth)*stretch,points:opening,direction:{...dir}})
    if(wing)for(const side of sides)wings(model,f,end,side)
  }
  const baseY=s=>road(s)-paving
  block(model,'lintel',stone,at,rect(-L,L,-barrel,barrel),soffit,baseY)
  if(paved){
    const lane=block(model,'carriageway',0x746e64,at,rect(-L,L,-half,half),baseY,road)
    plan.surfaces.push({...deckPanels[0],id:lane.id})
  }
  const pieces=model.full?Math.ceil(length/.83):1
  for(const end of sides)for(let i=0;i<pieces;i++){
    const a=length*i/pieces-L,b=length*(i+1)/pieces-L
    block(model,'coping',sandstone,at,rect(a,b,end<0?-barrel:half,end<0?-half:barrel),
      baseY,s=>road(s)+.078,{end})
  }
  for(const mesh of site?.meshes??[]){
    if(mesh.lift(deckPanels[0].points,{above:1.9})>0)
      throw new RangeError('The culvert road intersects a terrain mesh. Move the crossing or adjust the survey.')
    if(mesh.lift(xyzRing(bore,lower),{above:clearHeight})>0)
      throw new RangeError('Cut the intersecting terrain mesh out of the culvert opening.')
  }
  return model.compile()
}
