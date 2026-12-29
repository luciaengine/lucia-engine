import {template,blade,cluster,stock} from './vine-form.js'

// One grapevine tied to a split stake, without wires. The leaves, bunches
// and the pruned head come from the vineyard. This module plans the canes,
// binds them to the stake and files each part under its level of detail.
const forms=[
  {tip:1.68,lean:[.014,-.02],head:.31,canes:3,shoots:15,nod:[4,9],pale:false},
  {tip:1.75,lean:[-.024,.012],head:.24,canes:2,shoots:14,nod:[2,6,11],pale:false},
  {tip:1.58,lean:[.02,.022],head:.37,canes:4,shoots:15,nod:[7,12],pale:true}
]
const golden=2.39996
const hidden=-.2
const clamp=(v,a,b)=>Math.min(b,Math.max(a,v))

// Everything is planned before the level is chosen, so that each level keeps
// the same joints, birth clocks and outline.
function planVine(h,rng,variant){
  const {vec,direction}=h,form=forms[variant],{tip,lean,head,pale}=form
  const jitter=n=>n*(2*rng()-1)
  const axis=y=>vec(lean[0]*y,y,lean[1]*y)
  const phase=variant*2.1+rng()*.5
  // The trunk stands just beside the stake.
  const foot=direction(phase).multiplyScalar(.072)
  const crown=foot.clone().add(vec(0,head,0))
  const canes=[],shoots=[],leaves=[],bunches=[]
  // The canes run up to the ties and spring a little away in between.
  const knots=[.19,.6,1].map(t=>head+(tip*.73-head)*t)
  for(let i=0;i<form.canes;i++){
    const a=phase+Math.PI*.6+i*2*Math.PI/form.canes+jitter(.2),d=direction(a),bow=.02+.022*rng()
    const grip=axis(knots[0]).addScaledVector(d,.036)
    const path=[crown.clone(),crown.clone().lerp(grip,.5).addScaledVector(d,.022),grip]
    for(let j=1;j<=4;j++){
      const y=j<3?knots[0]+(knots[1]-knots[0])*j*.5:knots[1]+(knots[2]-knots[1])*(j-2)*.5
      path.push(axis(y).addScaledVector(d,.035+(j%2?bow:0)))
    }
    path.push(axis(knots[2]+.05+.05*rng()).addScaledVector(d,.046))
    canes.push({path,radii:path.map((_,j)=>.0105-.0055*j/(path.length-1))})
  }
  const ties=knots.map((y,i)=>({center:axis(y),r:.046-.002*i,spin:rng()*6,willow:(i+variant)%2===0}))
  for(let i=0;i<form.shoots;i++){
    const {path}=canes[i%form.canes]
    const f=(i+.5)/form.shoots,at=.7+f*(path.length-1.9),k=Math.floor(at)
    const base=path[k].clone().lerp(path[k+1],at-k)
    const a=phase+i*golden+jitter(.25),d=direction(a),nods=form.nod.includes(i)
    const end=Math.min(tip-.09-.27*rng()**2,base.y+.5+.24*rng())
    const reach=(.19-.075*f)*(.88+.24*rng())
    const points=[base]
    for(let j=1;j<=5;j++){
      const t=j/5
      const out=reach*Math.sin(Math.min(1,t*1.35)*Math.PI*.5)*(1-.36*t*t)
      const p=axis(base.y+(end-base.y)*t).addScaledVector(d,.035+out).addScaledVector(h.across(d),.03*Math.sin(t*5+i))
      // A few untied tips lean out of the bundle and nod.
      if(nods&&j>3)p.addScaledVector(d,j===4?.085:.215).add(vec(0,j===4?-.025:-.17,0))
      points.push(p)
    }
    shoots.push({points,birth:-.02+.05*rng()})
    const count=9
    for(let j=0;j<count;j++){
      const t=(j+.55+jitter(.2))/count*5,n=Math.min(4,Math.floor(t))
      const node=points[n].clone().lerp(points[n+1],t-n)
      const yaw=a+(j%2?1:-1)*(.5+.75*rng())+jitter(.3)
      const base=node.clone().addScaledVector(direction(yaw),.05+.045*rng()).add(vec(0,.02+jitter(.022),0))
      const young=j/count
      leaves.push({node,base,yaw,tilt:-.68+jitter(.46),roll:jitter(.6),size:(.178+jitter(.028))*(1-.42*young**3)*(1-.12*f),
        birth:.05+.62*t/5+.04*rng(),tone:clamp(.62*young+.45*rng(),0,1),extra:false})
      // Side shoots leaf out in the armpits and close the bush.
      if(j%3===1){
        const b=yaw+Math.PI*(.6+.5*rng())
        leaves.push({node,base:node.clone().addScaledVector(direction(b),.06+.03*rng()),yaw:b,tilt:-.5+jitter(.4),roll:jitter(.6),
          size:.098+.03*rng(),birth:.5+.24*rng(),tone:.45+.5*rng(),extra:true})
      }
    }
  }
  // The bunches hang from the low nodes, just below the first leaves.
  const amount=6
  for(let i=0;i<amount;i++){
    const a=phase+.7+i*2*Math.PI/amount+jitter(.24),d=direction(a)
    const y=head+.2+.24*((i*.618)%1)+jitter(.02)
    const node=axis(y+.035).addScaledVector(d,.055)
    const elbow=node.clone().addScaledVector(d,.075).add(vec(0,.022,0))
    const top=axis(y).addScaledVector(d,.185+.035*rng())
    bunches.push({node,path:[node,elbow,top],top,angle:a,birth:.2+.032*i+.012*rng(),seed:Math.floor(rng()*0x1000000)})
  }
  // Clear the leaves that would hide a bunch from outside.
  const open=leaves.filter(({base,yaw})=>!bunches.some(({top})=>{
    const x=base.x+.07*Math.cos(yaw),z=base.z+.07*Math.sin(yaw)
    return base.y<top.y+.04&&base.y>top.y-.2&&Math.hypot(x-top.x,z-top.z)<.085
  }))
  const reach=y=>.31-.13*clamp((y-.9)/.7,0,1)
  for(const leaf of open){
    const {base}=leaf
    leaf.depth=clamp(Math.hypot(base.x,base.z)/reach(base.y),0,1)
  }
  return {form,axis,foot,crown,canes,ties,shoots,leaves:open,bunches,phase,pale}
}

function palette({paint,leaf,pod},pale){
  const greens=Array.from({length:6},(_,i)=>{
    const m=paint(0x3f661f,0xd29a2e,.72,leaf)
    m.a.lerp(paint(0x9aba45,0,0).a,(i/5)**1.6*.7)
    m.b.lerp(paint(0xa6552a,0,0).a,.5*((i*.62)%1))
    return m
  })
  const berries=(pale?[[0x86a83f,0xc9bb4f],[0x9ab548,0xb9b348],[0x7fa03a,0xd6b858]]:
    [[0x86a83f,0x2f2142],[0x9ab548,0x3d3558],[0x7fa03a,0x3b1d38]]).map(([a,b])=>paint(a,b,.07,pod))
  return {greens,berries,
    bark:paint(0x5b4a3a,0x5b4a3a,.03),sawn:paint(0xa98d68,0xa98d68,.03),cane:paint(0x86592f,0x86592f,.05),
    shoot:paint(0x6f9238,0x8d5c2c,.3),petiole:paint(0x6f9238,0xa86a2e,.3,leaf),rachis:paint(0x85a041,0x84682f,.2,pod),
    stake:paint(0x8d7c68,0x8d7c68,.03),split:paint(0xa8937a,0xa8937a,.03),
    straw:paint(0xc7a55c,0xc7a55c,.2),willow:paint(0x7d5430,0x7d5430,.05),
    bloom:paint(0xb9c768,0xb9a84f,.5,3)}
}

// Hand the builder over to the vineyard's sweeps. Their part numbers pick
// the pigment here, and the triangles go to one index range.
function pen(b,mats,emit,offset){
  const pending=[]
  const indices={push(...ids){
    pending.push(...ids)
    while(pending.length>=3)emit(...pending.splice(0,3))
  }}
  function vertex(p,n,part,u=0,v=0,light=1){
    const {kind=0,joint=p,birth=hidden,tone=.5,shade=1,level=0}=part
    const mat=part.mat??(kind===3?mats.berries[Math.min(2,Math.floor(tone*3))]:kind===5?mats.rachis:kind===10?mats.sawn:mats.bark)
    const leafy=kind===2
    // Return from the vineyard's leaf tile to the blade, then to the
    // palmate tile shared with the wall climbers.
    const edge=leafy?(u-.5)/.72*1.6:2*(u%1)-1,t=leafy?((v-.19)/.79+.16)/1.16:clamp(v,0,1)
    if(!offset)return b.point(p,n,mat,t,edge,light*shade,joint,level,birth)
    // Sink the foot of the trunk so that it also meets a steep bank.
    const q=p.clone().add(offset)
    if(p.y<0)q.y-=.11
    return b.point(q,n,mat,t,edge,light*shade,q,0,birth)
  }
  return template({vertex,indices})
}

// A cleft stake keeps flat faces, sharp edges and a hewn tip.
function drawStake(b,h,plan,mats,compact){
  const {axis,form:{tip},phase}=plan,sides=compact?3:5
  const levels=compact?[-.14,tip]:[-.16,tip*.52,tip-.085,tip]
  const widths=compact?[1.06,.62]:[1.08,1,.93,.2]
  const uneven=i=>1+.17*Math.sin(i*2.4+phase*3)
  const at=(j,i)=>{
    const a=phase+i%sides*2*Math.PI/sides+.21*Math.sin(i%sides*3.1+phase)
    const twist=.05*Math.sin(j*2.6+phase)
    return axis(levels[j]).addScaledVector(h.direction(a+twist),.027*widths[j]*uneven(i%sides))
  }
  for(let i=0;i<sides;i++){
    for(let j=1;j<levels.length;j++){
      const quad=[at(j-1,i),at(j-1,i+1),at(j,i),at(j,i+1)]
      const n=quad[1].clone().sub(quad[0]).cross(quad[2].clone().sub(quad[0])).normalize()
      if(n.dot(quad[0].clone().sub(axis(levels[j-1])))<0)n.negate()
      const first=quad.map((p,k)=>b.point(p,n,i%2||j===3?mats.split:mats.stake,k<2?0:1,k%2?1:-1,
        (j===1&&k<2?.62:.86)+.13*Math.sin(i*2.3+k),p,0,hidden))[0]
      b.triangle(first,first+1,first+2,0);b.triangle(first+2,first+1,first+3,0)
    }
  }
}

function drawTie(b,h,{center,r,spin,willow},mats){
  const steps=8,mat=willow?mats.willow:mats.straw,turns=willow?1:2
  for(let k=0;k<turns;k++){
    const path=Array.from({length:steps+1},(_,i)=>{
      const a=spin+i*2*Math.PI/steps
      return center.clone().add(h.vec(r*Math.cos(a),k*.011+.006*Math.sin(a+k),r*Math.sin(a)))
    })
    b.stalk(path,path.map(()=>willow?.0034:.0045),mat,1,3,hidden,center,center)
  }
  for(const s of [-1,1]){
    const start=center.clone().addScaledVector(h.direction(spin),r)
    const end=h.step(start,h.direction(spin+s*.9),.045,s<0?-.034:.012)
    b.stalk([start,end],[.0034,.0016],mat,1,3,hidden,center,center)
  }
}

// The petiole belongs to its blade. It falls with the leaf in winter, and
// its end carries the same tissue coordinate, so both droop together.
function drawPetiole(b,h,node,base,yaw,mat,birth){
  const side=h.across(h.direction(yaw)),n=h.vec(0,1,0)
  const k=[[node,-1],[node,1],[base,-.7],[base,.7]].map(([p,w],i)=>
    b.point(p.clone().addScaledVector(side,.0019*w),n,mat,i<2?0:.138,0,i<2?.8:.95,node,1,birth,node))[0]
  b.triangle(k,k+1,k+2,1);b.triangle(k+2,k+1,k+3,1)
}

export function stakeVineShape(b,rng,h,variant=0,compact=false){
  const plan=planVine(h,rng,variant),mats=palette(h,plan.pale)
  drawStake(b,h,plan,mats,compact)
  if(compact)return drawStand(b,h,plan,mats)
  const {form,foot,canes,ties,shoots,leaves,bunches}=plan
  const fine=(x,y,z)=>b.triangle(x,y,z,2),middle=(x,y,z)=>b.triangle(x,y,z,1)
  const near=pen(b,mats,fine),coarse=pen(b,mats,b.coarseTriangle)
  // One random stream per level gives both heads the same cuts.
  const seed=rng(),stream=()=>{let x=seed;return ()=>(x=(x*7.13+.377)%1)}
  stock(pen(b,mats,b.coarseTriangle,foot),form.head,variant,0,stream())
  stock(pen(b,mats,fine,foot),form.head,variant,2,stream())
  for(const {path,radii} of canes)b.stalk(path,radii,mats.cane,0,4,hidden)
  for(const tie of ties)drawTie(b,h,tie,mats)
  for(const {points,birth} of shoots){
    // Each length waits for the one below it, so the tip travels upwards.
    for(let j=1;j<points.length;j++){
      const r=j=>.0044-.0006*j
      b.stalk([points[j-1],points[j]],[r(j-1),r(j)],mats.shoot,0,3,birth+(j-1)*.125,points[j-1])
    }
  }
  for(const {node,base,yaw,tilt,roll,size,birth,tone,extra,depth} of leaves){
    const mat=mats.greens[Math.min(5,Math.floor(tone*6))]
    const part={kind:2,joint:node,birth,tone,mat,shade:.56+.46*depth}
    drawPetiole(b,h,node,base,yaw,mats.petiole,birth)
    if(extra){
      // The side leaves fold into their node with the middle level.
      blade(pen(b,mats,middle),0,{...part,level:1},base,yaw,tilt,roll,size)
    }else{
      blade(coarse,0,part,base,yaw,tilt,roll,size)
      blade(near,depth<.55?1:2,part,base,yaw,tilt,roll,size)
    }
  }
  for(const {node,path,top,birth,seed} of bunches){
    const part={kind:5,joint:node,birth,tone:(seed%997)/997}
    b.stalk(path,[.0036,.0031,.0027],mats.rachis,0,3,birth,node)
    cluster(coarse,0,part,top,seed)
    cluster(near,1,part,top,seed)
    // The green flower head stands at the same node before the berries set.
    const d=top.clone().sub(node).normalize(),tip=top.clone().addScaledVector(d,.05)
    b.stalk([node,top.clone().lerp(node,.4),top,tip],[.002,.013,.011,.001],mats.bloom,1,4,birth,node)
  }
}

// A stand has about sixty triangles. Folded leaf masses overlap like
// shingles, and each one is fitted to the leaves that it replaces.
function drawStand(b,h,plan,mats){
  const {vec,direction,across}=h,{axis,foot,crown,canes,leaves,bunches,phase}=plan
  const ribbon=(from,to,r0,r1,angle,mat,shade)=>{
    const d=direction(angle),n=across(d);n.y=.3;n.normalize()
    const k=[[from,-r0],[from,r0],[to,-r1],[to,r1]].map(([p,r],i)=>
      b.point(p.clone().addScaledVector(d,r),n,mat,i<2?0:1,Math.sign(r),shade,p,0,hidden))[0]
    b.triangle(k,k+1,k+2,0);b.triangle(k+2,k+1,k+3,0)
  }
  const low=foot.clone().add(vec(0,-.1,0)),high=crown.clone().add(vec(0,.06,0))
  for(const a of [0,Math.PI*.5])ribbon(low,high,.027,.043,phase+a,mats.bark,.9)
  for(const [i,{path}] of canes.slice(0,2).entries())ribbon(path[1],path.at(-1),.012,.008,phase+i*1.6,mats.cane,.9)
  const rows=[6,8,8,8,6]
  const ys=leaves.map(l=>l.base.y).sort((a,b)=>a-b)
  const bottom=ys[Math.floor(ys.length*.04)]-.05,top=ys.at(-1)+.03,span=top-bottom
  for(const [r,count] of rows.entries())for(let i=0;i<count;i++){
    const angle=phase+(i+r*.5+.16*Math.sin(i*5.1+r*2.3))*2*Math.PI/count,d=direction(angle),side=across(d)
    const y=bottom+span*(r+.5)/rows.length
    const own=leaves.filter(({base})=>Math.abs(base.y-y)<span*.13&&
      Math.cos(Math.atan2(base.z,base.x)-angle)>Math.cos(Math.PI/count*1.7))
    if(!own.length)continue
    const radii=own.map(({base,yaw,size})=>(base.x+.6*size*Math.cos(yaw))*d.x+(base.z+.6*size*Math.sin(yaw))*d.z).sort((a,b)=>a-b)
    const outer=clamp(radii[Math.floor(radii.length*.8)],.09,.4)
    const mean=key=>own.reduce((sum,l)=>sum+l[key],0)/own.length
    const mat=mats.greens[clamp(Math.floor(mean('tone')*6)+(i*3+r)%3-1,0,5)]
    const crest=r===rows.length-1
    const wave=Math.sin(i*2.7+r*1.9+phase),half=outer*Math.tan(Math.PI/count)*(1.5-.09*r+.2*wave)
    const joint=axis(y),birth=mean('birth')
    const p=(up,out,w)=>axis(Math.min(y+up,top)).addScaledVector(d,out).addScaledVector(side,w)
    const n=d.clone().add(vec(0,.55,0)).normalize()
    // Point each mass downwards like the blades it stands for. The last row
    // points up instead and leaves the tip of the stake in the open.
    const corners=crest?[[p(-.13+.04*wave,outer*.86,-half),-1,.68],[p(-.13-.04*wave,outer*.8,half),1,.74],
      [p(.05+.07*wave,outer*.55,half*.6*wave),0,.88]]:[[p(.125+.05*wave,outer*.62,-half),-1,.78],[p(.125-.05*wave,outer*.7,half),1,.88],
      [p(-.17-.03*wave,outer*1.07,half*.5*wave),0,.64]]
    const k=corners.map(([q,edge,shade])=>b.point(q,n.clone().addScaledVector(side,.45*edge).normalize(),
      mat,edge&&!crest||crest&&!edge?.2:1,edge,shade,joint,0,birth))[0]
    b.triangle(k,k+1,k+2,0)
  }
  for(const [i,{node,top,angle,birth}] of bunches.entries()){
    const d=direction(angle),side=across(d),center=top.clone().addScaledVector(d,.05)
    const n=d.clone().add(vec(0,.25,0)).normalize()
    const k=[[-.052,.0],[.052,.012],[.006,-.19]].map(([x,y])=>
      b.point(center.clone().addScaledVector(side,x).add(vec(0,y,0)),n,mats.berries[i%3],.5,0,1,node,0,birth))[0]
    b.triangle(k,k+1,k+2,0)
  }
}
