import {stream} from '../geology.js'
import {createRockNoise} from '../landscaping-field.js'
import {Shell,lerp,clamp,ramp} from './shell.js'
import {crackNetwork,tidy,inset,centroid} from './voronoi.js'

const box=(w,d)=>[[-w/2,-d/2],[w/2,-d/2],[w/2,d/2],[-w/2,d/2]]

// Fast heat loss makes slender columns. The range spans a slowly cooled
// lava lake and a flow chilled by water.
export const columnWidth=cooling=>.6*(.3/.6)**clamp(cooling)

// One polygonal column following `map(u,v,t)`. Chamfers carry the edge
// highlight. The wide faces keep flat shading through area weighting.
function column(shell,poly,{map,from,to,level,steps,joints,detail,shade,phase,dish=0,gap=.009,weather=.5,buried=false,interior=false}) {
  const cell=inset(poly,gap)
  if(!cell)return
  const [cx,cy]=centroid(cell)
  const n=cell.length,near=detail&&level===0
  const bevel=near?.074+.021*Math.sin(phase*6.92):0
  const corners=[]
  for(let k=0;k<n;k++) {
    const p=cell[k]
    if(!bevel){corners.push([p.x,p.y]);continue}
    for(const q of [cell[(k+n-1)%n],cell[(k+1)%n]]) {
      const l=Math.hypot(q.x-p.x,q.y-p.y),s=Math.min(.28,bevel*.42/l)
      corners.push([p.x+(q.x-p.x)*s,p.y+(q.y-p.y)*s])
    }
  }
  // A distant shaft drops its least significant corner. A shaft
  // inside the flow can lose two. Never cut across its cap centre.
  for(let trim=0;level===2&&trim<(interior?2:1)&&corners.length>4;trim++){
    const n=corners.length
    let best=-1,loss=Infinity
    for(let k=0;k<n;k++) {
      const [x,y]=corners[(k+n-1)%n],[a,b]=corners[k],[u,v]=corners[(k+1)%n]
      const area=Math.abs((a-x)*(v-y)-(b-y)*(u-x))
      if(area<loss&&(u-x)*(cy-y)-(v-y)*(cx-x)>1e-5){best=k;loss=area}
    }
    if(best>=0)corners.splice(best,1)
  }
  const ring=(t,scale,tone,lift=0)=>corners.map(([a,b])=>{
    // Weathering takes a larger bite from an occasional corner. Keep the
    // intact outline on the shaft and leave all break centres unchanged.
    const loss=lift*weather*.13*Math.max(0,Math.sin(9*a+12*b+4.3*phase))**3
    const u=cx+(a-cx)*(scale-loss),v=cy+(b-cy)*(scale-loss)
    return shell.vertex(map(u,v,t+lift*((a-cx)*shade.dipX+(b-cy)*shade.dipY)),shade.color(t,tone),[u,t+phase,v])
  })
  shell.body(()=>{
    const rings=[]
    const span=to-from
    // Only a hanging column shows its lower break.
    if(near&&!buried)rings.push(ring(from,.93,.8),ring(from+Math.min(.035,span*.1),1,.92))
    else rings.push(ring(from,1,.85))
    const stops=[]
    for(let k=1;k<steps;k++)stops.push([from+span*k/steps,0])
    if(near)for(const y of joints)if(y>from+.12&&y<to-.12)stops.push([y,1])
    stops.sort((a,b)=>a[0]-b[0])
    // Successive drums crack away with slightly different outlines.
    let size=1,last=from
    for(const [t,joint] of stops) {
      if(t-last<.07&&!joint)continue
      rings.push(ring(t,size,1))
      if(joint) {
        // Detail must never consume the stream planning the next column.
        size=.947+.046*(.5+.5*Math.sin(phase*91.73+t*27.13))
        rings.push(ring(t+.016,size,.86))
      }
      last=t
    }
    const crown=Math.min(.05,span*.12)
    if(near||detail&&level===1)rings.push(ring(to-crown,size,1.03),ring(to,size*(.955-.05*weather),1.14,1))
    else rings.push(ring(to,size,1.08,1))
    shell.loft(rings)
    const mid=(t,tone)=>shell.vertex(map(cx,cy,t),shade.color(t,tone),[cx,t+phase,cy])
    shell.fan(rings[0],mid(from,.8),false)
    // Cross joints are shallow ball-and-socket faces.
    shell.fan(rings.at(-1),mid(to+dish,1.12+(dish<0?-.2:.06)),true)
  })
}

export function basalt({seed,id,level,form,size:[W,H,D],cooling,bend,root}) {
  const shell=new Shell()
  const r=stream(seed,id,'basalt/network'),f=stream(seed,id,'basalt/breaks'),c=stream(seed,id,'basalt/stain')
  const noise=createRockNoise(Math.floor(stream(seed,id,'basalt/field')()*1e6)+5)
  const pitch=columnWidth(cooling)
  const shade=(warm,dust=0)=>{
    const tone=.8+.42*c(),rust=warm*.42*c()**2.2
    const dipX=(c()-.5)*.2,dipY=(c()-.5)*.2
    return {dipX,dipY,color:(t,k)=>{
      const g=tone*k*(1+dust)
      return [g*(1+.36*rust),g*(1+.08*rust),g*(1-.16*rust)]
    }}
  }
  const cracks=(from,to,spacing)=>{
    const list=[]
    for(let y=from+spacing*(.3+f());y<to;y+=spacing*(.65+.8*f()))list.push(y)
    return list
  }
  const outer=cell=>cell.some(p=>p.edge===-1)
  const tidyCell=(cell,d)=>tidy(cell,d*.17)

  if(form==='causeway') {
    const outline=Array.from({length:20},(_,k)=>{
      const a=k/20*2*Math.PI,s=1+.09*noise.fbm2(Math.cos(a)*1.4,Math.sin(a)*1.4,2)
      return [Math.cos(a)*W/2*s,Math.sin(a)*D/2*s]
    })
    // The clipper needs a convex outline. Small noise can dent it, so take
    // a hull through the same points.
    const {cells}=crackNetwork(hullOf(outline),pitch,r,{relax:3,jitter:.62,open:true})
    for(const raw of cells) {
      if(raw.length<4)continue
      const cell=tidyCell(raw,pitch),[u,v]=centroid(cell)
      const x=u/W*2,z=v/D*2
      // An oblique shore platform descends in broad benches. A wave-cut
      // channel interrupts the middle bench and opens towards the sea.
      const bendLine=noise.fbm2(u*.42+3,v*.53,3)
      const coast=z+.28*x+.34*bendLine+.09*Math.sin(x*5)
      const inlet=Math.abs(x-.16-.22*z+.19*noise.fbm2(u*.38,v*.41+4,2))
      const breach=ramp(.31,.045,inlet)*ramp(-.58,.16,z)
      const slope=.076+.16*ramp(.68,.28,coast)+.19*ramp(.09,-.13,coast)
        +(.17+.18*ramp(.25,-.64,x))*ramp(-.31,-.58,coast)
        -.24*breach+.092*noise.fbm2(u*.82,v*.86,3)
      // Breaks concentrate on shared cooling levels. Neighbours therefore
      // form flat landings with single raised or missing drums.
      const tread=H*.078,steps=Math.round(clamp(slope,0,1)*H/tread+(f()-.5)*.84)
      const top=Math.max(.05,steps*tread+(f()-.5)*.045)
      const s=shade(.35,.1)
      column(shell,cell,{map:(a,b,t)=>[a+.035*t*bend,t,b],from:-root,buried:true,to:top,level,steps:1,detail:true,
        joints:cracks(0,top,tread*2.4),shade:s,phase:f()*3,dish:(f()-.62)*.075*pitch/.5,weather:.75})
    }
    return shell
  }

  if(form==='rosette') {
    // Cooling moves in from a curved surface. Column axes stay normal to it
    // and meet at the last warm centre.
    // An exposed sector of a flow. The source of cooling sits low in
    // the foot, with a different thickness on each side of the fracture.
    const a0=-.08,a1=Math.PI*.92,R=H*.72,middle=R*.62
    const width=(a1-a0)*middle
    const {cells}=crackNetwork(box(width,D),pitch*.93,r,{relax:2,jitter:.8,open:true})
    const y0=H*.158
    const frontTilt=(stream(seed,id,'basalt/front')()-.5)*.49
    for(const raw of cells) {
      if(raw.length<4)continue
      const cell=tidyCell(raw,pitch),[u,v]=centroid(cell)
      const a=(u/width+.5)*(a1-a0)+a0
      const breakLine=noise.fbm2(a*1.72+5,v*.62,3)
      const exit=clamp(.97+.28*breakLine+.18*Math.cos(2.4*a+frontTilt*7)+.16*(f()-.5),.54,1.22)
      const reach=R*exit*(1-.12*Math.abs(v/D))
      const map=(p,q,t)=>{
        const radial=t/R,theta=(p/width+.5)*(a1-a0)+a0
        const s=theta+bend*.38*radial**2+.11*Math.sin(2.6*theta+.5)*radial
        const x=W*(Math.cos(s)*radial*.55-.12+.11*radial*radial)
        // The break cuts obliquely into one side of the flow. Its apex
        // stays behind the column stumps instead of forming a visible hub.
        const face=q*(.82+.18*radial)+D*(-.14+.24*radial+.19*Math.sin(3*s)*radial)+frontTilt*x
        return [x,y0+Math.sin(s)*t-.135*x,face]
      }
      const from=R*(.16+.05*f())
      const front=ramp(-.06,.36,v/D)
      const broken=1-front*(.2+.49*ramp(-.31,.38,noise.fbm2(3.84*a,1.7*v,2))+.12*f())
      column(shell,cell,{map,from,to:lerp(from,reach,broken),level,steps:level===2?1:2,
        detail:outer(raw),joints:cracks(from,reach,1.3),shade:shade(.8),phase:f()*3,
        dish:(f()-.5)*.05,weather:.8})
    }
    boss(shell,[-.12*W,y0+.016*W,-D*.12],[W*.149,R*.31,D*.43],level,noise,shade(.4))
    // The buried half of the flow supports the rose.
    foot(shell,W*.48,D*.71,y0*2.26,root,level,noise,pitch,{r,f,shade,cracks,tidyCell})
    return shell
  }

  // Colonnade below, entablature above. The front of the colonnade has
  // dropped away in places and leaves pipes hanging from the upper tier.
  const arch=u=>-.115*(u/W*2)**2*W*.5
  const base=H*.6,crown=H-base
  const level0=u=>base*(1+.07*Math.sin(u*.8+seed)+.06*noise.fbm2(u*.5,3,2))
  const sway=.36*bend*base
  const map=(u,v,t)=>{
    const s=clamp(t/base,-.2,1.3),q=u/W*2
    return [u+sway*(s*s*(.62+.5*Math.sin(q*2.1+.6)))+q*.34*bend*s*s,t,v+arch(u)+.13*bend*Math.sin(s*2.4)*(.5+q*.4)]
  }
  const lower=crackNetwork(box(W,D),pitch,r,{relax:3,jitter:.7,open:true})
  for(const raw of lower.cells) {
    if(raw.length<4)continue
    const cell=tidyCell(raw,pitch),[u,v]=centroid(cell),edge=outer(raw)
    const top=level0(u)+.088*(f()-.5)
    const exposed=ramp(D*.05,D*.42,v),wing=ramp(.68,.98,Math.abs(u)/W*2)
    // A column inside the flow stays covered by its neighbours and the
    // entablature. The second row shows where the front has fallen.
    if(!edge&&v<D*.094)continue
    const zone=noise.fbm2(u*.75+9,2,2)*.5+.5
    const s=shade(.75)
    const props={map,level,detail:edge||v>0,shade:s,phase:f()*4,dish:(f()-.55)*.06}
    const steps=level===2?1:2
    if(exposed*(.55+.5*zone)>.36+.3*f()&&wing<.9) {
      // A broken colonnade retreats in clusters. Drums near the outer
      // margins survive higher, supporting the overlying cooled layer.
      const ridge=clamp(.44+.59*noise.fbm2(u*.83+2,v*.71,2))
      const stump=top*clamp(.043+.5*zone*f()**1.41+.14*wing+.28*ridge**1.75,.049,.595)
      const hang=top*clamp(.372+.43*f()-.16*wing+.16*ridge,.3,.91)
      column(shell,cell,{...props,from:-root,buried:true,to:stump,steps:1,joints:cracks(0,stump,.55)})
      if(exposed<.93||f()<.62)column(shell,cell,{...props,from:Math.max(hang,stump+.25),to:top,steps:Math.max(1,steps-1),joints:cracks(hang,top,1.1)})
    }else {
      const fall=wing*f()*.41*(.27+.73*exposed)
      column(shell,cell,{...props,from:-root,buried:true,to:top*(1-fall),steps,joints:cracks(0,top,1.15)})
    }
  }
  // A continuous band of less fractured lava carries the two sets of
  // columns. Without it a short upper shaft can hang clear of every
  // neighbour where a row of stumps has fallen away at the outer edge.
  shell.body(()=>{
    const rings=[],centres=[],steps=[20,10,5][level]
    const colour=[.63,.65,.69]
    for(let i=0;i<=steps;i++){
      const u=W*.975*(i/steps-.5),q=Math.abs(2*u/W)
      const wing=ramp(.68,1,q),scar=noise.fbm2(u*1.6,11.7,2)
      const toe=Math.max(.086*H,level0(u)-.46-.49*wing+.105*scar)
      const h=Math.max(.17,level0(u)+H*(.092+.048*scar)-.24*wing-toe)
      const [x,,z]=map(u,0,Math.min(base,toe))
      const face=.453+.024*scar,foot=(-root-toe)/h
      const section=[[-.23,foot],[.094,foot],[.12,.025],[face-.067,0],
        [face,.2],[face,.63],[.21,1],[-.32,.9],[-.445,.5],[-.392,.06],[-.26,.01]]
      const at=(v,t)=>[x,toe+t*h,z+D*v]
      rings.push(section.map(([v,t])=>shell.vertex(at(v,t),colour)))
      if(!i||i===steps)centres.push(at(-.071,.39))
    }
    shell.loft(rings)
    shell.fan(rings[0],shell.vertex(centres[0],colour),false)
    shell.fan(rings.at(-1),shell.vertex(centres[1],colour),true)
  })
  // Water entering from above chills the upper tier along many fronts. Its
  // slender columns fan between neighbouring cooling centres.
  const upper=crackNetwork(box(W*.985,D*1.04),Math.max(.25,pitch*.74),r,{relax:1,jitter:.95,open:true})
  const fan=u=>(1-.45*Math.abs(u)/W*2)*1.12*Math.sin(u*1.05+1.1+seed*.7)+.13*Math.sin(u*2.9+seed)
  // Columns that lean together run out of room, so they end early.
  const crowd=u=>ramp(.15,1.05,fan(u-.2)/.4-fan(u+.2)/.4)
  for(const raw of upper.cells) {
    if(raw.length<4)continue
    const cell=tidyCell(raw,pitch*.6),[u,v]=centroid(cell),edge=outer(raw)
    // A clipped splinter would stand above its neighbours as a loose blade.
    if(breadth(cell)<pitch*.42)continue
    const low=level0(u)-.18-.38*f()-.46*ramp(.68,1,Math.abs(u)/W*2)
    const q=Math.abs(u)/W*2
    const tall=crown*(.98-.61*q**2.6+.41*noise.fbm2(u*.62,v,3)-.26*ramp(.1*D,.5*D,v)*f())*(1-.36*crowd(u))
    // The local cooling direction belongs to the whole joint. Sampling
    // most of it at the centre prevents opposite walls crossing at the tip
    // where neighbouring columns converge. A small curl survives at the rim.
    const skew=noise.fbm2(u*1.12+9.4,v*1.24,2)
    const upperMap=(a,b,t)=>{
      const s=t-low,A=(fan(u+.24*(a-u))+.49*skew)*ramp(0,crown*.75,s)
      const B=.11*(b/D*2)+.44*skew
      // The roots turn inward to meet the solid band, even on a
      // tapering or heavily simplified column at the edge of the flow.
      const fused=1-ramp(0,Math.min(.94,crown*.65),s)
      const [x,,z]=map(a*(1-.028*fused),b*(1-.142*fused),Math.min(low,base))
      const sweep=Math.sin(A)*s*(.54-.14*q)
      return [x+sweep,low+s*(.74+.26*Math.cos(A)),z+B*s*.48]
    }
    if(tall<.22)continue
    // A cross joint cuts the exposed upper drums at different heights.
    // Reuse the middle ring of the shaft for one edge of this break.
    const tip=low+tall*(.9+.15*f()),exposed=edge&&v>0
    const cleft=low+(tip-low)*clamp(.49+.38*skew+.13*Math.cos(6*u+v),.22,.81)
    const broken=exposed&&level===0&&Math.min(tip-cleft,cleft-low)>.12
    const interior=!edge&&Math.abs(v)<D*.26
    column(shell,cell,{map:upperMap,from:low,to:tip,level,interior,steps:level===2||broken||interior?1:2,detail:exposed,
      joints:broken?[cleft]:[],shade:shade(.5,-.09),phase:f()*4,dish:(f()-.4)*.07,weather:1,gap:.006})
  }
  return shell
}

// Smallest distance between two parallel lines that enclose the cell.
function breadth(cell) {
  let least=Infinity
  for(let k=0;k<cell.length;k++) {
    const a=cell[k],b=cell[(k+1)%cell.length],l=Math.hypot(b.x-a.x,b.y-a.y)
    if(l<1e-6)continue
    let far=0
    for(const p of cell)far=Math.max(far,Math.abs((p.x-a.x)*(b.y-a.y)-(p.y-a.y)*(b.x-a.x))/l)
    least=Math.min(least,far)
  }
  return least
}

function foot(shell,W,D,top,root,level,noise,pitch,{r,f,shade,cracks,tidyCell}) {
  const {cells}=crackNetwork(box(W*2,D*1.25),pitch,r,{relax:2,jitter:.7,open:true})
  for(const raw of cells) {
    if(raw.length<4)continue
    const cell=tidyCell(raw,pitch),[u,v]=centroid(cell)
    const fall=Math.abs(u)/W
    const shelf=ramp(-.72,.24,u/W)
    const h=top*clamp(1.48-.83*shelf-.39*fall**2-.38*ramp(D*.08,D*.62,v)+.39*noise.fbm2(u,v,2)+(f()-.5)*.22,.11,1.46)
    column(shell,cell,{map:(a,b,t)=>[a*(1+.033*t)-.096*t,t,b+.27+.14*Math.sin(a*.91)],from:-root,buried:true,to:h,level,steps:1,detail:true,joints:cracks(0,h,.68),
      shade:shade(.5),phase:f()*3,dish:(f()-.6)*.05})
  }
}

// Massive core, where the shrinking lava has no remaining direction.
function boss(shell,[x,y,z],[a,b,c],level,noise,shade) {
  const n=[18,12,8][level],m=[9,6,4][level]
  shell.body(()=>{
    const rings=[]
    for(let j=1;j<m;j++) {
      const p=j/m*Math.PI,s=Math.sin(p),h=-Math.cos(p)
      rings.push(Array.from({length:n},(_,k)=>{
        const t=k/n*2*Math.PI,d=1+.16*noise.fbm3(Math.cos(t)*s*2,h*2,Math.sin(t)*s*2,2)
        return shell.vertex([x+a*Math.cos(t)*s*d,y+b*h*d,z+c*Math.sin(t)*s*d],shade.color(0,.75))
      }))
    }
    shell.loft(rings)
    shell.fan(rings[0],shell.vertex([x,y-b,z],shade.color(0,.7)),false)
    shell.fan(rings.at(-1),shell.vertex([x,y+b,z],shade.color(0,.8)),true)
  })
}

function hullOf(points) {
  const s=points.slice().sort((a,b)=>a[0]-b[0]||a[1]-b[1]),out=[]
  for(const pass of [s,s.slice().reverse()]) {
    const half=[]
    for(const p of pass) {
      while(half.length>1) {
        const [a,b]=[half.at(-2),half.at(-1)]
        if((b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0])>0)break
        half.pop()
      }
      half.push(p)
    }
    half.pop();out.push(...half)
  }
  return out
}

// A separate drum broken from a column. Centred for the contact solver.
export function drum({seed,id,level,size:[L,A,B]}) {
  const shell=new Shell(),r=stream(seed,id,'drum'),n=5+Math.floor(r()*2.6),turn=r()*6.28
  const poly=Array.from({length:n},(_,k)=>{
    const t=turn+(k+(r()-.5)*.42)/n*2*Math.PI
    return {x:Math.cos(t)*A/2,y:Math.sin(t)*B/2,edge:-1}
  })
  const tone=.85+.3*r()
  // Fallen drums rest on a long face, so the axis runs along X.
  column(shell,poly,{map:(u,v,t)=>[t,u,v],from:-L/2,to:L/2,level,steps:1,detail:true,gap:0,
    joints:L>A*1.7?[(r()-.5)*L*.3]:[],shade:{dipX:(r()-.5)*.35,dipY:(r()-.5)*.35,color:(t,k)=>[tone*k,tone*k,tone*k]},
    phase:r()*3,dish:(r()-.5)*.12*A,weather:1})
  return shell
}
