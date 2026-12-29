// Y up, metres. Topology in the local tangent frame of a free edge.
// Adjacent pieces use the exact same sampled cut, in opposite order. The
// native uncut surface remains continuous until a crack reaches that point.
const clamp = x => Math.max(0, Math.min(1,x))
export const ramp = (a,b,x) => {const t=clamp((x-a)/(b-a));return t*t*(3-2*t)}
export function randomStream(seed) {
  let n = seed >>> 0
  return () => {
    n = (Math.imul(1664525,n)+1013904223)>>>0
    return n/4294967296
  }
}

// Bending resistance scales with thickness squared. Load is normalized,
// deliberately independent of human weight or any safety limit. Growth
// times are stretched to make the sequence legible at 30 Hz.
export function edgeResponse(t,{force=1,thickness=.016,heel=.72,toe=1.19,detach=3.08,point=null}={}) {
  const ratio = Math.max(0,force)*( .016/Math.max(.004,thickness) )**2
  const support = ramp(heel,heel+.19,t)*.125 + ramp(toe-.085,toe+.31,t)*.875
  const unload = detach===Infinity ? 0 : ramp(detach,detach+.46,t)
  const stress = support*ratio*(1-unload)
  const crossing = threshold => {
    if(ratio < threshold) return Infinity
    if(threshold/ratio<=.125){
      const k=clamp(threshold/ratio/.125)
      return heel+.19*(.5-Math.sin(Math.asin(1-2*k)/3))
    }
    const f=clamp((threshold/ratio-.125)/.875)
    // Invert cubic smoothstep so the fracture clock survives a time seek.
    return toe-.085+.395*(.5-Math.sin(Math.asin(1-2*f)/3))
  }
  const cut=crossing(.35),fail=crossing(.71)
  const split=cut<=detach?cut:Infinity, release=fail<=detach?fail+.106:Infinity
  const age=t-split, free=t-release
  const bend=clamp(stress)*Math.min(thickness*.121,.0022)
  const plunge = ramp(-.02,.52,free)
  const drop = (.067*plunge+.009*ramp(.28,.65,free)*Math.exp(-Math.max(0,free-.5)*4)*Math.sin(15*(Math.max(-1,free)-.37)))*(1-unload)
  const hinge = .275
  return {t,stress,age,free,split,release,drop,bend,unload,hinge,detach,point,
    pitch:-Math.atan((bend+drop)/hinge),
    pressure:ramp(-.065,.13,age), opened:ramp(0,.29,free),
    wave:Math.max(-2,free), rise:.016*clamp(stress)*ramp(0,.26,free)}
}

const anchors = {
  a:[-.295,-.415], b:[-.173,-.267], c:[-.094,-.182], d:[-.062,-.143],
  e:[-.023,-.082], f:[.001,-.043], g:[.034,-.012], h:[.132,.013],
  i:[.196,.047], j:[.286,.073], k:[.454,.103], l:[.97,.145],
  m:[2.1,.19], n:[2.1,1.45], o:[-1.6,1.45], p:[-1.6,-1.45],
  q:[-.62,-1.45], r:[-.434,-.805],
  // Junctions under the sole and on the two fracture fans.
  A:[-.111,-.103], B:[-.186,-.087], C:[-.279,-.094],
  D:[-.287,.061], E:[-.143,.069], F:[-.079,.058], G:[-.022,.04],
  H:[.018,.027], I:[.116,.056], J:[.087,.098], K:[-.014,.113],
  L:[-.09,.206], M:[-.134,.312], N:[-.219,.399], O:[-.305,.467],
  P:[-.295,.251], Q:[-.207,.177], R:[-.193,.118], S:[-.234,.141],
  T:[-.043,-.043], U:[-.009,.016], V:[.035,.058], W:[-.101,.002]
}
const outlines = [
  ['plate','qrabcdeABCDERSQPONMLKJIijklmnop'],
  ['heel','BCDEW'], ['ball','ABW'],
  ['toe','ATUGFW'], ['back','eATf'], ['wedge','fTUHg'], ['lip','gHIh'],
  ['tip','hIi'], ['chip','UHVG'], ['blade','HVI'],
  ['sail','GVIJK'], ['heelChip','WEF'],
  ['wing','FGKL'], ['keel','EFLMQR'], ['spur','QMNOP'],
  ['shiver','QRS']
]
// Moving fragments use a hinge or a pressure point. Lateral drift is in
// metres in the tangent frame. The first long split remains attached inland.
const motion = {
  heel:[.04,.001,0,0,0], ball:[.015,.002,-.002,0,.03],toe:[0,.015,-.004,0,.06],
  back:[.09,.009,-.016,-.14,.043], wedge:[.01,.026,-.019,-.27,.23],
  lip:[.016,.018,-.012,-.12,.54], tip:[.15,.016,-.007,.06,.12],
  chip:[.035,.034,.006,.42,.15], blade:[.075,.026,.004,-.08,.24],
  sail:[.069,.012,.009,.05,.139], heelChip:[.076,.002,.001,-.025,-.03],
  wing:[.114,.01,.004,-.04,.07], keel:[.17,-.004,.003,.017,-.008],
  spur:[.25,-.001,.002,.01,0], shiver:[.21,0,0,.017,.024]
}
export function fractureGraph(seed=6138) {
  const rand=randomStream(seed)
  const points={}
  for(const [key,[x,z]] of Object.entries(anchors)) {
    const jitter = Math.min(.009,.001+Math.hypot(x,z)*.029)
    points[key]=[x+jitter*(rand()-.5),z+jitter*(rand()-.5)]
  }
  const edges=new Map()
  function edge(a,b) {
    const id = a<b?a+b:b+a
    if(!edges.has(id)){
      const [x,z]=points[id[0]], [X,Z]=points[id[1]]
      const length=Math.hypot(X-x,Z-z)
      const steps=Math.max(2,Math.min(96,Math.ceil(length/.0039)))
      const path=[[x,z]]
      const amp=Math.min(.01,.043*length)
      const phase=rand()*6.28,phi=rand()*6.28
      for(let j=1;j<steps;j++){
        const s=j/steps
        const w=Math.sin(s*Math.PI)**.45*(amp*(.58*Math.sin(6.7*s+phase)+.35*Math.sin(16*s+phi))+
          Math.min(.0024,length*.025)*(rand()-.5))
        path.push([x+(X-x)*s+(z-Z)/length*w,z+(Z-z)*s+(X-x)/length*w])
      }
      path.push([X,Z])
      edges.set(id,{path,uses:0})
    }
    const cut=edges.get(id)
    cut.uses++
    return a<b?cut.path:[...cut.path].reverse()
  }
  const pieces=outlines.map(([key,outline])=>{
    const polygon=[], boundaries=[]
    for(let i=0;i<outline.length;i++) {
      const a=outline[i], b=outline[(i+1)%outline.length]
      const path=edge(a,b)
      const section=edges.get(a<b?a+b:b+a)
      for(let j=1;j<path.length;j++) {polygon.push(path[j-1]);boundaries.push(section)}
    }
    const x=polygon.reduce((sum,p)=>sum+p[0],0)/polygon.length
    const z=polygon.reduce((sum,p)=>sum+p[1],0)/polygon.length
    return {key,polygon,boundaries,x,z,motion:motion[key]}
  })
  const cracks=[...edges.values()].filter(e=>e.uses===2).map(e=>e.path)
  // Seed smaller branches that end in intact ice instead of tracing
  // every released bit with the same width and colour.
  for(const [root,dx,dz] of [['L',-.18,.13],['K',.034,.23],['D',-.38,.14],['R',-.24,.34],['A',-.22,-.18],['C',-.36,-.16],['J',.43,.2],['E',-.07,.19]]){
    const path=[points[root]]
    let [x,z]=points[root]
    for(let i=0;i<44;i++) {
      x+=dx/44+.0022*(rand()-.5)+.0015*Math.sin(i*.32)
      z+=dz/44+.0022*(rand()-.5)+.0013*Math.cos(i*.35)
      path.push([x,z])
    }
    cracks.push(path)
  }
  return {pieces,cracks,edges}
}

export function shardPose(piece,state) {
  if(!piece.motion) return {x:0,z:0,y:0,rx:0,ry:0,rz:0}
  const [lag,dx,dz,tilt,roll]=piece.motion
  // A local load pins the hit piece first. Transmission to the remaining
  // pieces takes longer across the grain and attenuates with distance.
  const contact=state.point
  const distance=contact&&piece.key!==contact.piece ?
    Math.hypot((piece.x-contact.x)*.84,(piece.z-contact.z)*1.23):0
  const age=Math.max(0,state.free-(contact ? .64*distance+.26*lag : lag))
  const split=ramp(0,.36,age)
  const drift=.65*split+.35*(1-Math.exp(-age*1.65))
  const recoil=Math.exp(-Math.max(0,age-.19)*2.65)*Math.sin((age-.19)*13)
  const lifted=ramp(0,.175,age)*(1+.19*recoil)*(1-.97*ramp(.22,.85,age))
  const supported=contact?1-ramp(.021,.116,distance):Number(['heel','ball','toe','heelChip'].includes(piece.key))
  const pinned=supported*(state.detach===Infinity ? 1 : 1-ramp(state.detach+.11,state.detach+.78,state.t))
  const travel=drift*(1-.82*pinned)
  // The overturned shards displace water quickly, then float back close
  // to the free surface. A pressed fragment cannot spring up through a sole.
  const impulse=piece.key==='lip'?.013:piece.key==='sail'?.006:piece.key==='wedge'?-.009:0
  const bounce=impulse*lifted*(1-ramp(.221,.337,age))+Math.min(.0027,Math.abs(dx)*.108)*recoil*split
  const swing=lifted*(1-.79*pinned)
  return {x:dx*travel,z:dz*travel,y:bounce*(1-pinned),rx:tilt*swing,ry:dx*travel*3,rz:roll*swing,pinned}
}
