import { postRailPlan } from './zaun-pfosten.js'
import { gatePlan } from './zaun-tor.js'
import { frame } from './zaun-solids.js'
import { terrainSampler } from './zaun-terrain.js'
import { bounds } from './anschluss-flaechen.js'

export function fitSection(anchors, layout, posts, settings) {
  if (!['both','start','end','none'].includes(posts)) throw new RangeError('Choose both, start, end or none for posts.')
  if (!['bay','gate'].includes(layout)) throw new RangeError('Choose a bay or gate layout.')
  const [a,b]=anchors, {t,n,l}=frame(a,b), gate=layout==='gate'
  if (!gate && (l<1.2-1e-9 || l>3+1e-9)) throw new RangeError('Space the rail bearings 1.2 to 3 m apart.')
  if (!gate && settings.height-.4 < .15*(settings.rows-1)-1e-9)
    throw new RangeError('Raise the fence or use fewer rails to separate the mortises.')
  const plan=gate ? gatePlan(a,b,{...settings,inset:.08}) :
    postRailPlan({compilerReadyPoints:anchors,closed:false},{...settings,bay:l})
  const tangent={...t,y:0}, normal={...n,y:0}
  const ground=terrainSampler(settings).height
  const postSpan=gate?.16:.20
  const bearings=anchors.map((p,i)=>{
    const part=plan.parts[i], box=bounds(part.surface)
    const end=i?'end':'start'
    return {id:part.id,end,external:posts!=='both' && posts!==end,position:{...p,y:ground(p.x,p.z)},
      width:postSpan,depth:gate?.16:.15,bottomY:box.min.y,topY:box.max.y}
  })
  // Audit the actual tenons and both supports before removing host-owned
  // posts. Contact IDs still address the mating surfaces in the survey.
  const external=new Set(bearings.filter(b=>b.external).map(b=>b.id))
  const contacts=plan.contacts.map(({member,support,gap,x,z,lowerY})=>({
    member,support,gap,external:external.has(support),position:{x,y:lowerY,z}
  }))
  const mortises=[]
  if (!gate) for (const [i,post] of bearings.entries()) {
    for (const [row,s] of plan.parts[i].slots.entries()) {
      mortises.push({support:post.id,member:plan.parts[row+2].id,external:post.external,
        position:{...anchors[i],y:s.y+s.h/2},width:s.w,height:s.h,depth:postSpan})
    }
  }
  const fittings=plan.fittings ?? {hinges:[]}
  if (!gate && settings.form==='kantholz') {
    // The square rail has a flat 55 mm cheek on the route's positive face.
    const edge=(p,sign)=>({x:p.x+t.x*sign*.102+n.x*.055, z:p.z+t.z*sign*.102+n.z*.055,
      y:plan.parts[0].slots[0].y-.13})
    fittings.infill={from:edge(a,1),to:edge(b,-1),normal,height:settings.height-.09}
  }
  const joinery={layout,span:l,clearWidth:l-postSpan,tangent,normal,bearings,contacts,mortises,
    diagnostics:plan.diagnostics,...fittings}
  return {anchors,closed:false,runningM:l,joinery,parts:plan.parts.filter(p=>!external.has(p.id)),
    ...(plan.gates?{gates:plan.gates}:{}),
    footings:bearings.filter(b=>!b.external).map(b=>({id:b.id,position:b.position,embed:b.position.y-b.bottomY}))}
}
