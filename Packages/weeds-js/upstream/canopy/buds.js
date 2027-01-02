import {stream} from '../random.js'
import {foliage} from './habits.js'
import {shootPaths,cross,unit,pictureRadius} from './shoots.js'

// Linear diffuse reflectance. Young internode, older support, bud scales,
// petiole. Sunlit lime shoots redden and beech dulls to grey as it ages.
export const shootColour={
  oak:[[.259,.225,.070],[.194,.164,.125],[.317,.137,.041],[.318,.302,.073]],
  beech:[[.224,.097,.046],[.184,.149,.124],[.244,.076,.031],[.321,.281,.092]],
  lime:[[.207,.206,.063],[.222,.135,.075],[.396,.072,.037],[.317,.295,.061]],
  hornbeam:[[.212,.106,.066],[.166,.149,.121],[.260,.122,.056],[.278,.273,.074]]
}

// Metres on the unscaled shoot. Extra stalk length is a fraction of blade
// length, beyond the small space already left by the shoot generator.
const habit={
  oak:     {radius:.00143,stalk:.006,bud:.0055,wide:.00185,angle:.61},
  beech:   {radius:.00110,stalk:.079,bud:.0135,wide:.00134,angle:.58},
  lime:    {radius:.00115,stalk:.320,bud:.0064,wide:.00208,angle:.66},
  hornbeam:{radius:.00104,stalk:.094,bud:.0071,wide:.00121,angle:.21}
}
const budStream=variant=>stream(1833+variant*683)
export const shootRadius=(kind,variant,r=budStream(variant))=>habit[kind].radius*r.range(.94,1.06)

// The distant picture needs broader strokes. Its flat replacements in
// the close draw must grow out of the same bud as the detailed tubes.
export const twigRatio=(kind,v)=>shootRadius(kind,v)/pictureRadius(foliage[kind])

export const organ={wood:0,shoot:1,stalk:2,bud:3,scale:4,scar:5,spur:6}
const add=(a,d,t=1)=>a.map((v,i)=>v+d[i]*t)
const sub=(a,b)=>add(a,b,-1)
const dot=(a,b)=>a[0]*b[0]+a[1]*b[1]+a[2]*b[2]
const zero=[0,0,0]

// A rosette extends back along the final internode. On a short side shoot
// some bases reach past its last bend. Locate each on its own axis.
function socket(path,p){
  let best=Infinity,at
  for(let i=1;i<path.length;i++){
    const a=path[i-1],d=sub(path[i],a),s=Math.max(0,Math.min(1,dot(d,sub(p,a))/dot(d,d)))
    const q=add(a,d,s),e=sub(q,p),l=dot(e,e)
    if(l<best){best=l;at={p:q,d:unit(d),along:(i-1+s)/(path.length-1)}}
  }
  return at
}

// A rosette carries several buds on the same growth unit. Bend the
// centreline towards each socket by a fraction of a millimetre, keeping
// branch origins, blade positions and the terminal point unchanged.
function oakJoints(paths,leaves){
  const stops=new Map(paths.map(path=>[path,[]]))
  for(const l of leaves){
    const path=l.path,p=socket(path,l.node)
    const t=p.along*(path.length-1),i=Math.floor(t)
    if(i===path.length-1||Math.min(t-i,i+1-t)<.012)continue
    const side=unit(add(l.d,p.d,-dot(l.d,p.d)))
    l.node=add(p.p,side,.00048+.00038*l.h)
    stops.get(path).push({t,p:l.node})
  }
  for(const [path,list] of stops){
    list.sort((a,b)=>b.t-a.t)
    for(const {t,p} of list)path.splice(Math.ceil(t),0,p)
  }
}

// Three lists have different useful viewing distances. The woody axis
// survives longest, then the stalks, then the buds, scales and annual scars.
// The three spare wind fields hold the stalk extension in shoot coordinates.
export function shootDetail(kind,variant){
  const r=budStream(variant),f=habit[kind],oak=kind==='oak'
  const {paths,leaves,twigs}=shootPaths(foliage[kind],variant),axes=[],stalks=[],buds=[],numbers=[]
  if(oak)oakJoints(paths,leaves)
  const segment=(list,a,b,ra,rb,type,offset=zero)=>list.push(...a,ra,...b,rb,...offset,type)
  function bud(p,aim,size){
    const l=f.bud*size*r.range(.81,1.14),w=f.wide*size*r.range(.9,1.13),round=kind==='lime'||oak
    const base=add(p,aim,.32*l),chest=add(p,aim,l*(round?.72:.50)),tip=add(p,aim,l)
    segment(buds,p,base,.43*w,w,organ.bud)
    segment(buds,base,chest,w,(round?.84:.77)*w,organ.scale)
    if(round&&size>.62){
      const crown=add(p,aim,.92*l)
      segment(buds,chest,crown,.84*w,.48*w,organ.bud)
      segment(buds,crown,tip,.48*w,.04*w,organ.bud)
    }else segment(buds,chest,tip,(round?.84:.77)*w,.044*w,organ.bud)
  }
  const widths=new Map()
  for(const [j,path] of paths.entries()){
    const width=j?f.radius*r.range(.59,.83):shootRadius(kind,variant,r),n=path.length-1
    const radius=t=>width*(1-.46*t)
    widths.set(path,radius)
    for(let i=1;i<=n;i++){
      const p=path[i-1],q=path[i],a=radius((i-1)/n),b=radius(i/n)
      segment(axes,p,q,a,b,organ.shoot)
      // Bud-scale scars encircle the shoot just above last year's growth.
      if(i===1||!j&&i===Math.ceil(.61*n)){
        const d=unit(sub(q,p)),start=add(p,d,Math.min(.011,Math.hypot(...sub(q,p))*.25))
        for(const t of [0,.00115,.0021]){
          segment(buds,add(start,d,t),add(start,d,t+.00052),1.25*a,1.16*a,organ.scar)
        }
      }
    }
    const last=path[n],d=unit(sub(last,path[n-1]))
    const side=unit(cross(d,[0,0,1])),up=cross(side,d)
    bud(last,d,1)
    if(oak){
      // A compact group around the leader, never a solitary point.
      const turn=r()*6.28
      for(let k=0;k<3;k++){
        const a=turn+2.0944*k,out=add(side.map(x=>Math.cos(a)*x),up,Math.sin(a))
        bud(add(last,d,-.0012*(1+k)),unit(add(d,out,.84)),r.range(.68,.92))
      }
    }
  }
  for(const l of leaves){
    const at=socket(l.path,l.node),w=widths.get(l.path)(at.along)
    const along=at.d,side=unit(add(l.d,along,-dot(l.d,along))),end=add(l.p,l.d,l.L*f.stalk)
    let base=at.p
    if(oak){
      // Rounded heel on a short lateral spur. Retain the old blade anchor.
      const heel=add(base,unit(add(side,along,.3)),Math.min(.003,Math.hypot(...sub(end,base))*.4))
      segment(buds,add(base,along,-2*w),base,w,1.47*w,organ.spur)
      segment(buds,base,add(base,along,1.55*w),1.47*w,.98*w,organ.spur)
      segment(stalks,base,heel,.87*w,.69*w,organ.spur)
      base=heel
    }
    const thick=(kind==='lime'?.00069:.00049)*r.range(.81,1.19)
    segment(stalks,base,l.p,thick,thick*.68,organ.stalk,sub(end,l.p))
    numbers.push(l.h)
    // Axillary buds sit just above the stalk, almost flush in hornbeam.
    const aim=unit(add(along,side,f.angle*r.range(.7,1.24)))
    bud(add(base,side,.74*w),aim,(oak?.49:.66)*r.range(.85,1.12))
  }
  return {axes:new Float32Array(axes),stalks:new Float32Array(stalks),buds:new Float32Array(buds),numbers:new Float32Array(numbers),extension:f.stalk,twigs}
}
