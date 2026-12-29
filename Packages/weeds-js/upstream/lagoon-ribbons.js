// A runner carries several shoots. Each strap grows out in two ranks,
// rolls around its tangent and keeps a blunt sunlit tip at all distances.
function turtleGrass(b,rng,h,variant,compact){
  const {vec,direction,across,step,paint,leaf,pi,turn}=h
  const phase=rng()*turn
  const shoots=[vec(),step(vec(),direction(phase),.064,-.003,.026),
    step(vec(),direction(phase),-.049,-.003,-.032)]
  for(let i=0;i<(compact?5:18);i++){
    const rank=Math.floor(i/3),shoot=i%3,base=shoots[shoot]
    const level=i<6?0:i<12?1:2
    const a=phase+shoot*2.15+(rank%2)*pi+.29*(rank>>1)+.64*(rng()-.5)
    const d=direction(a),side=across(d),lean=.04+rng()*.16
    const length=(i===0?.406:(.31+.118*rng())*(1-rank*.041))*(.96+variant*.045)
    const bend=(i===0?.33:.35+.64*rng())+.181*rank
    const twist=(rng()-.5)*2.84,roll=(rng()-.5)*1.21
    const width=(.0072+.0038*rng())*(compact?1.69:level===0?1.12:.9)
    const green=rng()
    const baseMat=paint(0x125340,0x726334,.52,leaf)
    const tipMat=paint(green<.25?0xcad34e:green<.59?0x87bf47:0x3aa773,
      green<.6?0xf9cb65:0xc2b54d,.66,leaf)
    const steps=compact?2:4+2*level,columns=level===2?3:2
    const point=base.clone(),birth=level===0?-.2:.042*rank
    const wiggle=rng()*.37-.185
    for(let j=0;j<=steps;j++){
      const t=j/steps,m=(j-.5)/steps
      const angle=u=>lean+bend*u*u+wiggle*Math.sin(6*u)+.14*Math.sin(5.2*u+phase)
      if(j){
        point.addScaledVector(d,Math.sin(angle(m))*length/steps)
        point.y+=Math.cos(angle(m))*length/steps
        point.addScaledVector(side,twist*.037*length/steps*Math.sin(5*m))
      }
      const theta=angle(t),rotation=roll+twist*t+.17*Math.sin(5*t)
      const normal=d.clone().multiplyScalar(-Math.cos(theta))
      normal.y=Math.sin(theta)
      const edge=side.clone().multiplyScalar(Math.cos(rotation)).addScaledVector(normal,Math.sin(rotation))
      normal.multiplyScalar(Math.cos(rotation)).addScaledVector(side,-Math.sin(rotation))
      const half=width*(.63+.37*Math.sin(.28+t*2.64))*(1-.18*t**8)
      const mix=.07+.93*t**.74
      const mat={a:baseMat.a.clone().lerp(tipMat.a,mix),b:baseMat.b.clone().lerp(tipMat.b,mix),kind:leaf,thin:.48+.23*t}
      const start=b.mark()
      for(let k=0;k<columns;k++){
        const s=2*k/(columns-1)-1
        const p=point.clone().addScaledVector(edge,s*half).addScaledVector(normal,half*.17*(1-s*s))
        const n=normal.clone().addScaledVector(edge,.24*s).normalize()
        b.point(p,n,mat,t,s,(.53+.54*t)*(.95+.11*(1-Math.abs(s))+.046*s),base,level,birth)
      }
      if(j)b.strip(start,columns,level)
      if(!compact&&j===steps){
        const cap=[]
        for(const s of [-1,1]){
          const p=point.clone().addScaledVector(edge,s*half*.58).addScaledVector(d,half*.64*Math.sin(theta))
          p.y+=half*.64*Math.cos(theta)
          cap.push(b.point(p,normal,tipMat,1,s*.58,1.08,base,level,birth))
        }
        b.triangle(start,cap[0],cap[1],level)
        b.triangle(start,cap[1],start+1,level)
        if(columns===3)b.triangle(start+1,cap[1],start+2,level)
      }
    }
  }
}

// Opposite pinnae grow from a continuous midrib. Merge neighbouring
// leaflets into a broad scalloped outline for the last stand mesh.
function feather(b,rng,h,variant,compact){
  const {vec,direction,across,paint,leaf,turn}=h
  const phase=turn*rng()
  for(let i=0;i<(compact?3:7);i++){
    const level=compact||i<2?0:i<4?1:2
    const a=phase+i*2.39996+rng()*.36,d=direction(a),side=across(d)
    const length=(i===0?.34:.207+.134*rng())*(.94+.045*variant)
    const sweep=i===0?.045:.073+rng()*.111
    const roll=rng()-.5,bow=.044*(rng()-.5)
    const base=d.clone().multiplyScalar(i===0?0:.012+.028*rng())
    const tint=paint(0x086453,0x446338,.42,leaf),tip=paint(i%3===0?0xaff071:0x38ca91,0xeccd73,.68,leaf)
    const count=compact?5:level===0?7:level===1?10:15
    const birth=level===0?-.2:level*.094
    const width=.032+rng()*.017
    let last
    for(let j=0;j<=count;j++){
      const t=j/count
      const center=base.clone().addScaledVector(d,sweep*t*t).addScaledVector(side,bow*Math.sin(5.2*t))
      center.y=length*(t-.135*t**3)
      const tangent=d.clone().multiplyScalar(2*sweep*t)
      tangent.y=length*(1-.405*t*t)
      tangent.normalize()
      const n=vec().crossVectors(side,tangent).normalize()
      const twist=roll*(.82+1.72*t)+.25*Math.sin(t*5)
      const lateral=side.clone().multiplyScalar(Math.cos(twist)).addScaledVector(n,Math.sin(twist))
      n.multiplyScalar(Math.cos(twist)).addScaledVector(side,-Math.sin(twist))
      const half=width*(.036+.964*Math.max(0,Math.sin(Math.PI*t**1.22))**.62)
      const mat={a:tint.a.clone().lerp(tip.a,t*.87),b:tint.b.clone().lerp(tip.b,t),kind:leaf,thin:.54}
      const stem=b.mark()
      for(const s of [-1,1]){
        const spread=compact?half*(j%2?1:.73):.0048-.0025*t
        const joint=center.clone().addScaledVector(lateral,s*spread)
        b.point(joint,n,mat,t,s,1.08,base,level,birth)
      }
      const prior=last
      if(j){
        b.triangle(prior,prior+1,stem,level)
        b.triangle(stem,prior+1,stem+1,level)
      }
      last=stem
      if(compact||j===0||j===count)continue
      // The exact same edge is shared by the rachis and the blade.
      for(let k=0;k<2;k++){
        const s=k*2-1,previous=prior+k
        const edge=n.clone().addScaledVector(lateral,.29*s).normalize()
        const distal=center.clone().addScaledVector(lateral,half*s).addScaledVector(n,half*.17)
          .addScaledVector(tangent,length/count*.22+half*(.22+.3*t))
        const young={a:mat.a.clone().lerp(tip.a,.29),b:mat.b.clone().lerp(tip.b,.29),kind:leaf,thin:.64}
        const top=b.point(distal,edge,young,t,s,1.065,base,level,birth)
        const bottom=b.point(distal.clone().addScaledVector(tangent,-length/count*.336)
          .addScaledVector(lateral,-half*.12*s),edge,young,t,s,.83,base,level,birth)
        if(level===2){
          const q=center.clone().addScaledVector(lateral,half*s*.59).addScaledVector(n,half*.24)
            .addScaledVector(tangent,half*(.053+.131*t))
          const high=b.point(q,edge,mat,t,.6*s,1.18,base,level,birth)
          const low=b.point(q.clone().addScaledVector(tangent,-length/count*.57),edge,mat,t,.6*s,.76,base,level,birth)
          b.triangle(previous,stem+k,low,level)
          b.triangle(low,stem+k,high,level)
          b.triangle(low,high,bottom,level)
          b.triangle(bottom,high,top,level)
        }else{
          b.triangle(previous,stem+k,bottom,level)
          b.triangle(bottom,stem+k,top,level)
        }
      }
    }
  }
}

export function ribbonShape(kind,b,rng,h,variant,compact){
  if(kind==='turtleGrass')turtleGrass(b,rng,h,variant,compact)
  else feather(b,rng,h,variant,compact)
}
