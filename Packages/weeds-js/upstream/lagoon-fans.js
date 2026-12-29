// An open shell of Padina is a sector, folded into a shallow funnel.
// Each growth band lives directly on the blade. No stacked decals or
// near-coplanar strips to shimmer across the scalloped margins.
const pi=Math.PI
const mix=(m,n,t)=>({kind:m.kind,thin:m.thin+(n.thin-m.thin)*t,
  a:m.a.clone().lerp(n.a,t),b:m.b.clone().lerp(n.b,t)})
function scrollAlga(b,rng,h,variant,compact){
  const {vec,direction,across,paint,leaf}=h
  const root=vec(),phase=rng()*2*pi
  const dark=paint(0x783117,0x964a26,.36,leaf)
  const ochre=paint(0xd76117,0xdf952b,.53,leaf)
  const gold=paint(0xffa731,0xffd26a,.64,leaf)
  const pearl=paint(0xffdb82,0xffefb7,.73,leaf)
  function fan(index,size,lean){
    const level=compact||index<2?0:index<4?1:2
    const a=phase+.77+2.39996*index+.24*rng()
    const forward=direction(a),side=across(forward)
    const length=.24*size*(.96+.047*rng())
    const arc=.85+.16*rng(),offset=.45*(rng()-.5)
    const fx=2*pi*rng(),roll=(rng()-.5)*.51
    const origin=forward.clone().multiplyScalar(index===0?0:.008+.011*rng())
    const bias=variant*.027+rng()*.052
    function blade(t,u){
      const theta=u*arc+offset*(.24+.76*t)
      const rift=u-.28*Math.sin(fx)
      const notch=1-.135*Math.exp(-((rift/.125)**2))-.103*Math.exp(-(((u+.56)/.14)**2))
      const edge=notch*(1+.035*Math.sin(theta*8+fx)+.018*Math.cos(theta*15-fx))
      const r=t*(1+(edge-1)*t*t)
      const lip=Math.max(0,(t-.917)*12)
      const crease=.062*Math.sin(theta*5.2+fx)+.036*Math.sin(theta*9.44-fx)
      const s=.55*r*Math.sin(theta)
      const d=(.51*r+.49*r*r)*lean+.21*r*u*u+crease*r**1.32+roll*r*u-.049*lip*lip
      const p=origin.clone().addScaledVector(side,s*length).addScaledVector(forward,d*length)
      p.y=length*(r*(.18+.82*Math.cos(theta))*(1-.37*lean*lean)+.038*Math.sin(5.2*t)*s)
      return p
    }
    const rings=compact?[1]:level===0?[.21,.43,.514,.656,.719,.86,.936,1]:
      level===1?[.37,.82,1]:[.25,.515,.69,.906,1]
    const sectors=compact?8:level===0?20:level===1?8:12
    const base=b.point(origin,forward,dark,0,0,.62,origin,level,-.2,root)
    const rows=[]
    for(let i=0;i<rings.length;i++){
      const t=rings[i],rim=i===rings.length-1
      const band=i%2===0?1.06:.71
      const row=[]
      for(let j=0;j<=sectors;j++){
        const u=j/sectors*2-1,p=blade(t,u)
        const tangent=blade(t,u+.003).sub(blade(t,u-.003))
        const rise=blade(t+.002,u).sub(blade(t-.002,u))
        const normal=vec().crossVectors(rise,tangent).normalize()
        const inner=mix(dark,ochre,Math.min(1,t*1.54))
        const mat=mix(inner,rim||i%2===0?pearl:gold,rim?(compact?.29:.56):Math.min(1,.61*t*t+bias))
        const shade=(.88+.113*Math.cos(u*11+fx)+.08*t)*(rim?1:band)
        row.push(b.point(p,normal,mat,t,u,shade,origin,level,-.2,root))
      }
      rows.push(row)
    }
    function surface(rings,step,emit){
      let prev
      for(const row of rings){
        for(let i=step;i<row.length;i+=step){
          if(!prev)emit(base,row[i-step],row[i])
          else{emit(prev[i-step],prev[i],row[i-step]);emit(row[i-step],prev[i],row[i])}
        }
        prev=row
      }
    }
    if(!level&&!compact)surface([rows[2],rows[7]],2,b.coarseTriangle)
    surface(rows,1,(i,j,k)=>b.triangle(i,j,k,!level&&!compact?2:level))
  }
  fan(0,1,.17)
  fan(1,.83,.41)
  fan(2,.73,.68)
  if(compact)return
  fan(3,.63,.82)
  fan(4,.59,.63)
  fan(5,.56,.82)
  fan(6,.43,.91)
}

// Halimeda is a chain of flattened, calcified segments. A fork leaves
// a pad at its shoulder and the youngest tips are a much paler green.
function cactus(b,rng,h,variant,compact){
  const {vec,direction,across,paint,leaf}=h
  const root=vec(),phase=rng()*2*pi
  const kelp=paint(0x235940,0x535f22,.36,leaf)
  const lime=paint(0x88be40,0xb6b142,.48,leaf)
  const chalk=paint(0xd4e575,0xfce58a,.52,leaf)
  function chain(index,count){
    const level=compact||index<2?0:index===2?1:2
    const a=phase+index*2.39996+.2*rng(),front=direction(a)
    const length=[.263,.227,.186,.181,.17][index]*(.961+.05*rng()+.016*variant)
    const span=length/count,tilt=index===0?.025:.26+.13*index
    function pad(start,angle,lean,size,rank,branch){
      const edge=across(direction(angle)),width=size*(.46+.135*rng())
      const up=vec(0,1,0).addScaledVector(edge,lean).addScaledVector(front,tilt).normalize()
      const facing=vec().crossVectors(up,edge).normalize()
      edge.crossVectors(facing,up).normalize()
      const middle=start.clone().addScaledVector(up,size*.5)
      const tone=Math.min(1,(rank+.44)/count+.038*rng())
      const mat=tone<.68?mix(kelp,lime,tone/.68):mix(lime,chalk,(tone-.68)/.32)
      const detail=compact?0:Math.max(branch?1:0,level)
      const joint=branch?start:root
      const center=b.point(middle.clone().addScaledVector(facing,size*.085),facing,mat,.5,0,.98,
        start,detail,-.2,level?root:joint)
      const sides=compact?4:detail===0?12:detail===1?8:10
      const outline=[],vein=[]
      let cap,fork
      for(let j=0;j<sides;j++){
        const theta=2*pi*j/sides,x=Math.sin(theta),y=Math.cos(theta),t=(y+1)*.5
        const reach=width*(.96+.34*y+.075*Math.cos(3*theta+angle))
        const p=middle.clone().addScaledVector(edge,reach*x).addScaledVector(up,size*(.5*y-.055*Math.max(0,y)**6+.036*x))
        p.addScaledVector(facing,size*(.027*y-.043*x*x))
        if(j===0)cap=p
        if(j===Math.max(1,Math.round(sides/6)))fork=p
        if(j===sides/2)p.copy(start)
        const n=facing.clone().addScaledVector(edge,x*.75).addScaledVector(up,y*.66).normalize()
        const id=b.point(p,n,mix(mat,chalk,t**3*.34),t,x,.53+.4*t,start,detail,-.2,level?root:joint)
        if(!compact&&!detail){
          const q=middle.clone().lerp(p,.74).addScaledVector(facing,size*(.045+.02*Math.cos(theta*4)))
          const inner=facing.clone().addScaledVector(edge,x*.37).addScaledVector(up,y*.35).normalize()
          vein.push(b.point(q,inner,mix(mat,chalk,.035+.13*t),.5+.71*(t-.5),x*.74,
            .69+.44*t+.064*Math.sin(theta*5+angle),start,0,-.2,root))
        }
        outline.push(id)
      }
      const at=(i,step)=>[center,outline[i],outline[(i+step)%sides]]
      if(!compact&&!detail)for(let i=0;i<sides;i+=2)b.coarseTriangle(...at(i,2))
      for(let i=0;i<sides;i++){
        if(!vein.length){b.triangle(...at(i,1),detail);continue}
        const j=(i+1)%sides
        b.triangle(center,vein[i],vein[j],2)
        b.triangle(vein[i],outline[i],vein[j],2)
        b.triangle(vein[j],outline[i],outline[j],2)
      }
      return {cap,fork}
    }
    let base=root
    const branches=[]
    for(let i=0;i<count;i++){
      const sign=i%2?1:-1,roll=sign*(.095+.22*rng())
      const size=span*(1.106+.075*Math.sin(i*3+a))
      const {cap,fork}=pad(base,a+.34*i+.39*rng(),roll,size,i,false)
      if((i===1||i===count-2)&&i<count-1)branches.push({fork,i,sign,size})
      base=cap
    }
    if(compact)return
    for(const {fork,i,sign,size} of branches){
      const start=b.mark()
      const heading=a+.42*i-.42
      const {cap}=pad(fork,heading,.94,size*.78,i+.41,true)
      pad(cap,heading-.37,.44+sign*.17,size*.67,i+1.24,true)
      b.attach(start,Math.max(level,1),level?root:fork)
    }
  }
  chain(0,5)
  chain(1,4)
  if(compact)return
  chain(2,4)
  chain(3,3)
  chain(4,3)
}

export function fanShape(kind,b,rng,h,variant,compact){
  if(kind==='scrollAlga')scrollAlga(b,rng,h,variant,compact)
  else cactus(b,rng,h,variant,compact)
}
