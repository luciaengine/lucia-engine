import {floret,planeFrame} from './botany.js'
import {fruitHull} from './fruit-hull.js'

const pi=Math.PI,tau=2*pi
const golden=2.39996323

// A folded lamina and broad teeth. In the middle distance its margin
// straightens onto the same edges, leaving the central rib and the tip.
function blade(b,h,base,a,span,width,rise,roll,mat,clock,compact,smooth=false,level=0){
  const d=h.direction(a),s=h.across(d),bow=span*(smooth?.238:.205)
  const n=compact?2:smooth?(span>.089?8:4):level===1?4:5
  let last
  for(let i=0;i<=n;i++){
    const t=i/n,bulge=smooth?1.151-.29*t:1.188-.34*t
    const w=width*(.021+.979*Math.sin(pi*t)**(smooth?.817:.678))*bulge
    const p=h.step(base,d,t*span,rise*t+bow*4*t*(1-t),roll*span*.153*t*t)
    const tangent=h.step(h.vec(),d,span,rise+4*bow*(1-2*t),roll*span*.306*t).normalize()
    const axis=s.clone().addScaledVector(tangent,-s.dot(tangent)).normalize()
    axis.applyAxisAngle(tangent,roll*(.44+.56*t))
    const up=h.vec().crossVectors(axis,tangent).normalize()
    const normal=up.clone().addScaledVector(d,.23*t).normalize()
    if(compact){
      if(i===1){
        const id=b.point(base,normal,mat,0,0,.74,base,0,clock)
        const tip=h.step(base,d,span,rise,roll*span*.153)
        b.point(tip,normal,mat,1,0,1.08,base,0,clock)
        for(const sign of [-1,1]){
          const q=p.clone().addScaledVector(axis,sign*w*1.388).addScaledVector(up,-.28*w)
          const k=b.point(q,normal,mat,.48,sign,.94,base,0,clock)
          b.triangle(id,id+1,k,0)
        }
        return
      }
      continue
    }
    const core=b.point(p,normal,mat,t,0,.84+.33*t,base,level,clock)
    const edges=[],edgeIds=[],wide=smooth&&span>.089&&!level
    for(const sign of [-1,1]){
      const phase=a+sign*1.46,wave=Math.sin(phase+t*10.86)
      const fullness=smooth?.042:.126
      const arm=w*(1+sign*Math.sin(a+t*7)*.107+fullness*wave)
      const turn=(smooth?.21:.255)+wave*(smooth?.039:.083)
      const q=p.clone().addScaledVector(axis,sign*arm).addScaledVector(up,-turn*arm)
        .addScaledVector(tangent,arm*wave*.079)
      const face=normal.clone().addScaledVector(axis,sign*(turn+.317)).addScaledVector(tangent,-.101*wave).normalize()
      const m=wide?p.clone().addScaledVector(axis,sign*.537*arm).addScaledVector(up,-turn*.183*arm):null
      const mid=wide?b.point(m,normal.clone().lerp(face,.33).normalize(),mat,t,.537*sign,.751+.34*t,
        base,2,clock,p.clone().lerp(q,.537)):core
      const k=b.point(q,face,mat,t,sign,.673+.27*t+.068*wave,base,level,clock)
      edges.push(q);edgeIds.push(k)
      if(!last)continue
      const prev=last.edgeIds[sign<0?0:1]
      if(wide){
        b.coarseTriangle(last.core,prev,k)
        b.coarseTriangle(last.core,k,core)
        b.triangle(last.core,prev-1,k,2)
        b.triangle(prev-1,prev,k,2)
        b.triangle(last.core,k,mid,2)
        b.triangle(last.core,mid,core,2)
      }else{
        b.triangle(last.core,prev,k,level)
        b.triangle(last.core,k,core,level)
      }
      if(smooth)continue
      const foot=last.edges[sign<0?0:1],seat=foot.clone().lerp(q,.58)
      const reach=width*(i===1?.203:i===n?.155:.243)*(.82+.34*wave)
      const tooth=seat.clone().addScaledVector(axis,reach*sign).addScaledVector(tangent,.972*reach)
      const tier=level||i===1||i===n?2:1
      const id=b.point(tooth,face,mat,t-.42/n,sign,.8+.22*t,base,tier,clock,seat)
      b.triangle(prev,id,k,tier)
      if(tier===1&&!level&&i%2){
        const heel=foot.clone().lerp(tooth,.359)
        const extra=heel.clone().addScaledVector(axis,sign*.615*reach).addScaledVector(tangent,.294*reach)
        const j=b.point(extra,face,mat,t-.71/n,sign,.95,base,2,clock,heel)
        b.triangle(prev,j,id,2)
      }
    }
    last={core,edges,edgeIds}
  }
}

// A long tomato petiole bears several pairs of opposite leaflets.
// A pepper has a single, much broader and smoother blade at each node.
function leaf(b,h,base,a,length,lean,stem,green,phase,compact,pepper,clock,level=0){
  const d=h.direction(a),side=h.across(d)
  if(pepper){
    const start=h.step(base,d,.032,.01)
    if(!compact)b.stalk([base,start],[.0023,.00152],stem,level)
    blade(b,h,compact?base:start,a,length+(compact?.032:0),length*.319,
      lean-.104*length,Math.sin(phase)*.83,green,clock,compact,true,level)
    return
  }
  const bend=length*.177
  const nodes=[0,.24,.524,.793,1].map(t=>h.step(base,d,length*t,
    lean*t+bend*4*t*(1-t),.044*length*t*Math.sin(phase)))
  if(compact){
    const face=h.vec().crossVectors(side,nodes[4].clone().sub(base)).normalize()
    const id=b.point(base,face,green,0,0,.76,base,0,clock)
    const mid=nodes[2],tip=h.step(nodes[4],d,.52*length,-.086*length)
    b.point(mid,face,green,.48,0,1.15,base,0,clock)
    b.point(tip,face,green,1,0,1.12,base,0,clock)
    for(const sign of [-1,1]){
      const q=mid.clone().addScaledVector(side,sign*.618*length).addScaledVector(face,-length*.215)
      const k=b.point(q,face,green,.48,sign,.87,base,0,clock)
      b.triangle(id,id+1,k,0);b.triangle(k,id+1,id+2,0)
    }
    return
  }
  const first=b.mark()
  b.stalk(nodes,[.0034,.003,.0025,.0019,.0013],stem,level)
  for(let j=1;j<=3;j++)for(const sign of [-1,1]){
    const q=phase+j+sign*.16
    const base=nodes[j].clone().lerp(nodes[j+1],sign<0?.12:.009)
    const span=length*(j===1?.445:j===2?.62:.512)*(1+.09*Math.sin(q*7))
    blade(b,h,base,a+sign*(1.46-j*.167+.096*Math.sin(q)),span,span*.317,
      span*(-.32+.34*Math.cos(4.41*q)),sign*.86*Math.sin(q*7),green,clock,false,false,j===1?2:Math.max(level,j===3?1:0))
    if(j===2){
      const size=span*.43
      blade(b,h,nodes[j-1].clone().lerp(base,.46),a+sign*1.72,size,size*.39,
        -.19*size,sign*.29,green,clock,false,true,2)
    }
  }
  blade(b,h,nodes[4],a+.16*Math.cos(phase),length*.62,length*.206,lean*.43-.05*length,
    .4*Math.cos(phase*3),green,clock,false,false,level)
  b.attach(first,level,base)
}

// The broad shoulder of a ripe tomato folds into its stem socket.
// Bell peppers have four raised quarters and a recessed blossom end.
const round=[[-.032,.294],[.036,.645],[.149,.858],[.307,.986],[.468,1.036],
  [.634,.997],[.775,.888],[.931,.618],[1.008,.245]]
const bell=[[-.056,.464],[.008,.812],[.162,.983],[.345,1.012],[.684,.953],
  [.863,.875],[.997,.706],[1.038,.488],[1.011,.218]]
const distant=[[.232,.936],[.696,.932]]

function hanging(b,h,node,d,mat,calyx,phase,r,birth,compact,pepper,stretch){
  const down=h.vec(d.x*.154,-1,d.z*.154).addScaledVector(h.across(d),.076*Math.sin(phase)).normalize()
  const profile=compact?distant:pepper?bell:round
  const deep=r*stretch
  const tilt=.54+.35*Math.cos(phase*7.357),warmth=.44+.39*Math.sin(phase*5.61+1.6)
  // The shoulder stays green longer than the sun-facing cheek. Carry
  // both swatches in the vertex colours for hosts without a skin shader.
  const skin=profile.map(([t,w])=>{
    const cap=Math.max(0,1-t*3.1)**2
    const fresh=mat.a.clone(),ripe=mat.b.clone()
    fresh.r*=.76+.45*t-.23*cap
    fresh.g*=1.07-.247*cap
    ripe.r*=.925+.11*warmth-.47*cap
    ripe.g*=.64+warmth*.53
    ripe.b*=.61+.56*t
    ripe.g+=cap*(pepper?.049:.044)+tilt*(pepper?.01:.031)*(1-t)**2
    return [t,w*r,{...mat,a:fresh,b:ripe}]
  })
  fruitHull(b,h,node,down,deep,skin,compact?6:pepper?20:18,mat,birth,phase,
    {refine:!compact,lobes:pepper?4:5,ribs:pepper?.12:.042,flute:pepper?.116:.012,rough:.017,bend:r*.096*Math.cos(phase)})
  if(compact)return
  const {ray}=planeFrame(h,down)
  const count=pepper?5:6,up=down.clone().negate()
  // Fold each calyx along the rib and curl its slender tip back.
  // Sepals and skin use the very same hinge during setting and picking.
  for(let i=0;i<count;i++){
    const a=phase+tau*(i+.079*Math.cos(i*2.35+phase))/count
    const radial=ray(a),side=h.vec().crossVectors(radial,down)
    const span=r*(pepper?.625:1.04)*(1+.158*Math.cos(7.7*i+phase))
    const roll=.45*Math.sin(i*1.78+phase)
    const arch=r*(pepper?.273:.246+.111*roll)
    const tier=i%2
    const start=b.point(node,up,calyx,0,0,.61,node,tier,birth)
    for(const t of [.34,.687]){
      const p=node.clone().addScaledVector(radial,span*t)
        .addScaledVector(side,roll*.125*span*t*t)
        .addScaledVector(up,arch*(1.55*t-.97*t*t))
      const face=up.clone().addScaledVector(radial,t*.82).normalize()
      const width=r*(pepper?.247:.168)*(t<.5?1:.59)
      for(const sign of [-1,1]){
        const v=p.clone().addScaledVector(side,width*sign).addScaledVector(up,roll*width*sign)
        const n=face.clone().addScaledVector(side,sign*.285-roll).normalize()
        b.point(v,n,calyx,t,sign,.687+.51*t+.133*sign*roll,node,tier,birth)
      }
    }
    const curl=pepper?.022:.116+.252*Math.sin(phase*3.71+i*4.92)
    const tip=node.clone().addScaledVector(radial,span).addScaledVector(side,.206*roll*span)
      .addScaledVector(up,curl*r)
    const edge=b.point(tip,up.clone().addScaledVector(radial,.32-curl).normalize(),calyx,1,0,1.137,node,tier,birth)
    b.triangle(start,start+1,start+2,tier)
    b.strip(start+3,2,tier)
    b.triangle(edge-2,edge-1,edge,tier)
  }
}

function truss(b,h,base,a,phase,variant,scale,materials,compact,pepper,high){
  const {stem,calyx,fruit,bloom,pollen}=materials
  const d=h.direction(a),s=h.across(d)
  const count=pepper?1:high?3:4
  const arm=pepper?.115:.134,gap=variant===1?.061:.071
  const neck=h.step(base,d,arm*scale,.04*scale,.014*scale)
  const nodes=[neck]
  for(let i=1;i<count;i++){
    const sag=(.004*i+.0103*i*i)*(.925+.176*Math.cos(phase+i*.411))
    nodes.push(h.step(neck,d,i*gap*scale,-sag*scale,
      (.007*i*Math.cos(phase)+.0018*i*i*Math.sin(phase))*scale))
  }
  const along=[base]
  if(!compact){
    along.push(h.step(base,d,.245*arm*scale,.021*scale,-.012*scale))
    along.push(h.step(base,d,.635*arm*scale,.039*scale,-.004*scale))
  }
  along.push(...nodes)
  b.stalk(along,along.map((_,i)=>(.0053-.00306*i/(along.length-1))*scale),stem,0,compact?3:4)
  for(let i=0;i<count;i++){
    const q=phase+1.977*i,p=nodes[i],sign=i%2?-1:1
    const bend=(pepper?.026:.048)*scale*sign*(1+.133*Math.cos(q))
    const joint=p.clone().addScaledVector(s,bend).addScaledVector(d,scale*(.031+.009*Math.sin(q*2.3)))
    joint.y-=scale*(pepper?.031:.034+.011*Math.cos(q))
    if(compact)b.stalk([p,joint],[.0042,.0027],stem)
    else{
      // The pedicel rises from its fork and turns down under the load.
      const bendAt=t=>{
        const turn=.5*t+t*t*(2-1.5*t)
        const v=p.clone().lerp(joint,turn)
        v.y=p.y+(joint.y-p.y)*t*t+Math.sin(pi*t)*(.0146+.0047*Math.sin(q))*scale
        return v.addScaledVector(s,bend*.175*Math.sin(pi*t))
      }
      const k=scale*(pepper?1.39:1)
      b.stalk([p,bendAt(.28),bendAt(.55),bendAt(.704),bendAt(.864),joint],
        [.0034,.00277,.00328,.00304,.00298,.0052].map(w=>k*w),stem,0,4)
    }
    const birth=.176+Math.min(.505,(pepper?.449:.292)*base.y+.056*i+.068*(.5+.5*Math.sin(phase+2.41*i)))
    const radius=scale*(pepper?.055:variant===1?.039:.047)*(1+.068*Math.sin(q*7)-.061*i)
    const stretch=pepper?2.08+.261*Math.cos(q):variant===1?2.36:variant===2?1.56:1.777
    hanging(b,h,joint,d,fruit,calyx,q,radius,birth,compact,pepper,stretch)
    const n=d.clone().multiplyScalar(.78).addScaledVector(s,.38*sign)
    n.y=-.63;n.normalize()
    if(!compact||!i)floret(b,h,joint,n,scale*(pepper?.019:.021),bloom,compact||i===0?0:1,q,pollen,5,birth)
  }
}

export function nightshadeShape(name,b,rng,h,variant,compact){
  const pepper=name==='bellPepper'
  const {paint,leaf:kind,pod,flower}=h
  const greens=(pepper?[0x286030,0x3f822e,0x579f37,0x75aa35]:[0x255936,0x37743b,0x709b3f,0x94b638])
    .map((hex,i)=>paint(hex,[0x947b39,0xada14b,0xc3ac4c,0xc2b05d][i],.71,kind))
  const red=(pepper?[0xe7360c,0xffbb1d,0xf4620e]:[0xe62a15,0xd92818,0xed3a12])[variant]
  const stem=paint(pepper?0x4f8136:0x779741,0x948744,.31)
  const mat={stem,calyx:paint(0x427b30,0x53792e,.21,pod),
    fruit:paint(pepper?0x559337:0x9db736,red,.125,pod),
    bloom:paint(pepper?0xfff9cd:0xffcb13,0xe4ab47,.66,flower),
    pollen:paint(pepper?0xe3ac38:0xf08a13,0xd78e29,.47,flower)}
  const yaw=(rng()-.5)*.381,scale=.938+.093*rng()
  const root=h.vec(0,-.013,0),side=pepper?.175:.247
  const collar=h.vec(-.011,scale*(pepper?.155:.201),-.019)
  b.stalk([root,h.vec(.013,.083,-.008),collar],pepper?[.013,.011,.009]:[.017,.015,.013],stem,0,compact?3:6)
  // Two lateral shoots lean away from the crown. The central tip bends
  // back so that the trusses remain visible between the fans of foliage.
  if(!pepper){
    for(let i=0;i<3;i++){
      const anchor=root.clone().lerp(collar,.735+.096*i)
      leaf(b,h,anchor,3.98+2.397*i,.236,-.083,stem,greens[i%2],.54+i,compact,false,.045)
    }
  }
  for(let j=0;j<3;j++){
    const a=yaw+[1.5*pi,.223,pi-.18][j]
    const len=scale*(j===0?(pepper?.544:.922):pepper?.432-.043*(j-1):.755-.098*(j-1))*(.928+.146*rng())
    const run=(j?side:side*.526)*(.92+.174*rng())
    const d=h.direction(a),phase=tau*rng()
    const nodes=[collar]
    const n=pepper?6:j?5:7
    for(let i=1;i<=n;i++){
      const t=i/n
      nodes.push(h.step(collar,d,run*t*(1.71-.71*t),len*t,Math.sin(i*1.04+phase)*t*.044))
    }
    const shoot=[collar]
    for(let i=1;i<=n;i++){
      const bend=nodes[i-1].clone().lerp(nodes[i],.51)
      if(!compact)shoot.push(bend.addScaledVector(h.across(d),.0042*Math.cos(i+phase)))
      shoot.push(nodes[i])
    }
    b.stalk(shoot,shoot.map((p,i)=>(j?.0084:.0101)*(1-.765*i/(shoot.length-1))),stem,0,compact?3:5)
    for(let i=1;i<=n;i++){
      const t=i/n,angle=a+golden*i+phase*.14+.25*(rng()-.5)
      const reach=(pepper?.193:.239)*(.923+.24*rng())*(1-.229*t**3)
      const lean=reach*(.751*t+.583*(rng()-.893))
      const green=greens[Math.min(3,Math.floor(t*2.7+.97*rng()))]
      const stage=.015+.34*t
      leaf(b,h,nodes[i],angle,reach,lean,stem,green,phase+i,compact,pepper,stage)
      if(pepper)leaf(b,h,nodes[i],angle+2.99,reach*.97,lean-.027,stem,green,phase-i,compact,true,stage,compact?0:i%2)
      else if(i===n||i===n-1||i===2)leaf(b,h,nodes[i],angle+2.86,reach*.847,.067-.098*Math.sin(i+phase),stem,greens[i%3],phase-i,compact,false,stage,compact?0:1)
    }
    const fruitAngle=yaw+[1.53,.975,2.095][j]
    const lower=j===0?2:pepper?2:j===1?3:2
    truss(b,h,nodes[lower],fruitAngle,phase,variant,scale,mat,compact,pepper,false)
    if(!j||pepper){
      const angle=fruitAngle+(!j?-.69:j===1?-1.287:1.36)
      truss(b,h,nodes[n-1],angle,phase+3.46,variant,scale*.86,mat,compact,pepper,true)
    }
    if(!compact){
      // A late spray stays in flower above the first ripe crop.
      for(let i=0;i<3;i++){
        const d=h.direction(a+i*2.13)
        const center=h.step(nodes[n],d,.054,.037+.014*i)
        b.stalk([nodes[n],center],[.002,.0012],stem,1)
        const face=d.clone();face.y=.49
        floret(b,h,center,face,.024,mat.bloom,1,phase+i,mat.pollen,5,.656)
      }
    }
  }
}
