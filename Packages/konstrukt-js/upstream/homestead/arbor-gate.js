import { workshop, stations } from '../workshop/frame.js'
import { axis, emitGate, gateSettings, measureClearance, range } from './fence.js'

const timber=0x845d3e
const point=([x,y,z])=>({x,y,z})

// The authored endpoints are the two front post centres. Keep the four
// heads in one level frame and rake the gate leaf independently below.
export function buildArborGate(kind,points,options={},heightAt=()=>0){
  const [a,b]=points, length=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||length<1-1e-8||length>3+1e-8)throw new RangeError('Give the gate two front posts 1 to 3 m apart.')
  const size=.14, depth=range(options,'depth',.86,.58,1.8)
  const height=range(options,'height',2.2,1.85,3.2)
  const spacing=range(options,'spacing',.43,.22,.85)
  const {style='board',braces=true}=options
  if(!['board','stake','picket'].includes(style))throw new RangeError('Choose board, stake or picket infill.')
  if(typeof braces!=='boolean')throw new TypeError('Choose true or false for the side braces.')
  const o={...gateSettings({...options,gate:options.gate??'single',gateWidth:length-size}),
    style,height:range(options,'gateHeight',1.04,.7,1.48),gap:range(options,'gap',.03,.005,.12)}
  const f=workshop(kind,[{x:-1,z:0},{x:1,z:0}],o,heightAt)
  const frame=axis(a,b), at=frame.pos, {plan}=f
  const postSites=[0,-depth].flatMap(d=>[0,length].map(x=>{
    const foot=point(at(x,0,d))
    return {...foot,groundY:heightAt(foot.x,foot.z),size}
  }))
  const ground=postSites.map(p=>p.groundY)
  for(const s of stations(0,length,Math.ceil(length/.18)))for(const t of [0,-depth/2,-depth]){
    const [x,,z]=at(s,0,t)
    ground.push(heightAt(x,z))
  }
  const header=Math.max(...ground)+height
  if(header-Math.min(...ground)>5||header+.3>1e5||Math.min(...ground)<-99999.7)
    throw new RangeError('Use a more level site for the gate.')
  Object.assign(plan,{kind,anchors:points,axisLength:length,length,width:depth+size,gates:[],fasteners:[],seed:o.seed,detail:o.detail})
  for(const [i,p] of postSites.entries()){
    const bottom=p.groundY-.18
    const post=f.beam(i<2?'gate-post':'post',[p.x,bottom,p.z],[p.x,header+.018,p.z],
      size,size,timber,'wood',frame.tangent)
    p.id=post.id
    plan.footings.push({id:post.id,position:{x:p.x,y:p.groundY,z:p.z},embed:.18})
  }
  const clear=length-size,centre=point(at(length/2,0))
  centre.y=heightAt(centre.x,centre.z)
  if(o.gate!=='none'){
    const [left,right]=postSites
    const slope=(right.groundY-left.groundY)/length
    const gate=emitGate(f,o,{frame,a:left,b:right,span:length,slope,maxAngle:90},{at:length/2})
    if(Math.max(left.groundY,right.groundY)+gate.lift+o.height+.14>header)
      throw new RangeError('Raise the header or lower the gate to clear its swing.')
    plan.gates.push(gate)
  }
  const cross=(role,x,y,a,b,w,h)=>f.beam(role,at(x,y,a),at(x,y,b),h,w,timber)
  for(const d of [0,-depth])
    f.beam('arbor-header',at(-.21,header+.08,d),at(length+.21,header+.08,d),.16,.155,timber)
  const n=Math.max(2,Math.round(length/spacing))
  for(const s of stations(0,length,n))cross('arbor-rafter',s,header+.212,-depth-.27,.27,.078,.152)
  for(const [i,s] of [0,length].entries()){
    const low=Math.max(postSites[i].groundY,postSites[i+2].groundY)+.22
    const high=header-.18
    for(const y of [low,high])cross('side-rail',s,y,-depth+.058,-.058,.09,.085)
    if(braces)for(const sign of [-1,1]){
      const x=s+sign*.024
      f.beam('side-cross',at(x,sign<0?low+.012:high-.012,-depth+.067),
        at(x,sign>0?low+.012:high-.012,-.067),.058,.044,timber)
    }
  }
  plan.arborGate={clearWidth:clear,depth,height,rafters:n+1,header:point(at(length/2,header))}
  plan.connectors.push({id:'entrance',position:centre,direction:point(frame.normal),width:clear})
  const result=f.finish()
  if(plan.gates.length)measureClearance(result.group,plan,heightAt)
  return result
}
