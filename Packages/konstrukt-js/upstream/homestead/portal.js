import { BufferAttribute, BufferGeometry } from 'three'
import { build as wall } from '../stonecraft/index.js'
import { workshop, stations } from '../workshop/frame.js'
import { axis, emitGate, measureClearance } from './fence.js'
import { portalRoof } from './clay-roof.js'

const iron=0x323d38, brass=0xb48c55
const colors={iron,oak:0x735136,green:0x3c594c}
const pair=(n,fn)=>{for(let i=0;i<n;i++)fn(i)}

// Fixed iron fanlight. Every spoke ends on the same circular intrados that
// sets out the voussoirs. The doors can move freely underneath the transom.
function fanlight(f,frame,p) {
  const {width:w,centerY,springY:y,radius:r}=p
  const angle=Math.atan2(w/2,y-centerY)
  const at=(x,Y,z=0)=>frame.pos(x+w/2,Y,z)
  const rim=t=>at((r-.01)*Math.sin(t),centerY+(r-.01)*Math.cos(t))
  f.beam('transom',at(-w/2-.015,y),at(w/2+.015,y),.047,.07,iron,'metal')
  f.tube('fan-rim',stations(-angle,angle,f.low?12:24).map(rim),.018,iron)
  const num=2*Math.round(w*2.35)+1
  const start=at(0,y+.016)
  pair(num,i=>{
    const t=angle*(2*(i+1)/(num+1)-1)
    f.tube('fan-ray',[start,rim(t)],.009,iron,'metal',f.low?4:8)
  })
  if(!f.low) {
    const radius=Math.min(.14,w*.1)
    f.tube('fan-arc',stations(0,Math.PI,16).map(t=>at(Math.cos(t)*radius,y+Math.sin(t)*radius,.014)),.011,iron)
    f.tube('fan-boss',[at(0,y,-.045),at(0,y,.045)],.049,brass,'metal',12)
  }
}

// A recessed hinge lining closes the gap to the stone. Its return fits
// inside the hinge pin so that leaves can swing in either direction.
function lining(f,frame,p,count) {
  for(let i=0;i<count;i++) {
    const seat=offset=>i?p.width-offset:offset
    const [x,,z]=frame.pos(seat(.023),0)
    const bottom=Math.min(p.sillY-.02,f.ground(x,z)-.025)
    const strip=(role,s,w,d,inset=0)=>f.beam(role,frame.pos(seat(s),bottom+inset),
      frame.pos(seat(s),p.springY-Math.max(.04,inset)),
      w,d,iron,'metal',frame.tangent)
    strip('hinge-lining',.020,.054,.082)
    if(!f.low)strip('lining-bead',.055,.020,.028,.006)
  }
}

function doorFrame(f,o,leaf,frame,pos,grade) {
  const timber=o.door!=='iron', finish=colors[o.door], material=timber?'wood':'metal'
  const start=.027,end=leaf.width,stile=Math.min(.064,(end-start)*.20)
  const span=end-start-2*stile,h=o.springY-grade(0)-.048
  if(h<.56||span<.06)throw new RangeError('Raise the arch or reduce the slope within the swing.')
  const rail=(role,y,height,depth=.052,tint=finish)=>f.beam(role,
    pos(start+stile-.009,y),pos(end-stile+.009,y),height,depth,tint,material)
  for(const s of [start+stile/2,end-stile/2])
    f.beam('door-stile',pos(s),pos(s,h),stile,.058,finish,material,frame.tangent)
  const lo=.15*h,hi=.83*h
  // Leave the ends of the stiles visible beyond the two outer rails.
  rail('door-rail',.048,.088)
  rail('door-rail',h-.038,.068)
  for(const y of [lo,hi])rail('door-rail',y,.047)
  const w=Math.max(2,Math.round(span/(timber?.105:.095)))
  const x=i=>start+stile+span*(i+.5)/w
  if(timber) {
    pair(w,i=>f.beam('door-board',pos(x(i),.08),pos(x(i),h-.058),span/w-.003,.031,finish,'wood',frame.tangent))
    for(const y of [lo+.051,hi-.051])rail('raised-bead',y,.018,.046)
  } else {
    const base=h*.30
    // Let the lower panel run behind the hinge rail, seated in the
    // foot and bar rail. Its buried ends stop just inside both stiles.
    const bottom=.048+.088/2-.002,top=base-.045/2+.002,mid=(bottom+top)/2
    f.beam('kick-plate',pos(start+stile-.003,mid),pos(end-stile+.003,mid),top-bottom,.026,finish,material)
    rail('door-rail',base,.045)
    pair(w,i=>{
      const s=x(i)
      f.beam('door-bar',pos(s,base),pos(s,h-.043),.018,.018,iron,'metal',frame.tangent)
      if(!f.low)for(const y of [base+.05,hi-.04])
        f.tube('door-collar',[pos(s,y-.018),pos(s,y+.018)],.017,brass,'metal',8)
    })
    const radius=Math.min(span/w-.013,h-hi-.068-.024)/2
    if(!f.low&&radius>.022)for(let i=1;i<w;i++) {
      const centre=(x(i)+x(i-1))*.5
      const ring=stations(0,Math.PI*2,16).map(t=>
        pos(centre+radius*Math.cos(t),hi+radius*Math.sin(t)+.024+radius))
      f.tube('door-ring',ring,.008,iron,'metal',6)
    }
  }
  return {low:lo,high:hi,face:.031}
}

// Joining the metalwork to an iron parapet must keep one mesh per material.
// The hinge rig reads member ranges in this order, even far from world zero.
function attach(shell,gate) {
  const meshes=new Map(shell.group.children.map(m=>[m.name,m]))
  const offsets=new Map()
  for(const m of meshes.values()) {
    const g=m.geometry
    const n=g.attributes.position.count
    const indices=n>65535?new Uint32Array(n):new Uint16Array(n)
    for(let i=0;i<n;i++)indices[i]=i
    g.setIndex(new BufferAttribute(indices,1))
    offsets.set(m.name,n/3)
  }
  for(const m of [...gate.group.children]) {
    const target=meshes.get(m.name)
    if(!target){shell.group.add(m);continue}
    const a=target.geometry,b=m.geometry,g=new BufferGeometry()
    const delta=m.position.clone().sub(target.position)
    b.translate(delta.x,delta.y,delta.z)
    for(const [key,attr] of Object.entries(a.attributes)) {
      const right=b.attributes[key].array
      const data=new Float32Array(attr.array.length+right.length)
      data.set(attr.array);data.set(right,attr.array.length)
      g.setAttribute(key,new BufferAttribute(data,attr.itemSize))
    }
    const count=a.attributes.position.count
    const total=count+b.index.count
    const order=count+b.attributes.position.count>65535?new Uint32Array(total):new Uint16Array(total)
    order.set(a.index.array)
    for(let j=0;j<b.index.count;j++)order[count+j]=count+b.index.getX(j)
    g.setIndex(new BufferAttribute(order,1))
    g.computeBoundingBox();g.computeBoundingSphere()
    target.geometry=g
    a.dispose();b.dispose();m.material.dispose()
  }
  for(const part of gate.plan.parts){
    part.triangleStart+=offsets.get(part.material)??0
    shell.plan.parts.push(part)
  }
  shell.plan.gates=gate.plan.gates
  shell.plan.fasteners=gate.plan.fasteners
}

export function build(kind,points,options,heightAt=()=>0) {
  const {gate='double',door='iron',gateAngle=0,secondAngle=gateAngle,roof='none'}=options
  const wingProfile=options.wingProfile??'level'
  const wingDrop=options.wingDrop??.65
  const baseHeight=options.height??2.95
  if(!Number.isFinite(baseHeight))throw new TypeError('Expected a finite portal wall height.')
  const nominalHeight=Math.max(.95,Math.min(4.2,baseHeight))
  if(!['none','clay'].includes(roof))throw new RangeError('Choose a clay roof or none.')
  if(!['level','stepped'].includes(wingProfile))throw new RangeError('Choose level or stepped portal wings.')
  if(!Number.isFinite(wingDrop)||wingDrop<.2||wingDrop>1.2)
    throw new RangeError('Choose a wing drop between 0.2 and 1.2 m.')
  if(roof==='clay'&&options.parapet!==undefined&&options.parapet!=='none')
    throw new RangeError('Leave the masonry crown free for the tiled roof.')
  if(!['none','single','double'].includes(gate)||!Object.hasOwn(colors,door))
    throw new RangeError('Choose an open arch, a single or double door and an iron, oak or green finish.')
  if(gate!=='none'&&(!Number.isFinite(gateAngle)||!Number.isFinite(secondAngle)))
    throw new TypeError('Expected finite gate angles in degrees.')
  const shell=wall('vineyardWall',points,{
    ...options,passage:true,buttresses:options.buttresses??false,niches:options.niches??'none',
    height:wingProfile==='stepped'?Math.max(.95,nominalHeight-wingDrop):baseHeight,
    width:options.width??.58,openingWidth:options.openingWidth??1.55,
    openingHeight:options.openingHeight??2.52,parapet:options.parapet??(roof==='clay'?'none':'turned')
  },heightAt)
  const {plan}=shell,p=plan.portal
  if(wingProfile==='stepped') {
    const corners=section=>{
      const left=section.left.samples,right=section.right.samples
      return [left[0],left.at(-1),right.at(-1),right[0]].map(q=>({x:q.x,y:section.topY,z:q.z}))
    }
    const center=plan.sections[p.section]
    const wings=plan.sections.filter(section=>section.index!==p.section).map(section=>({
      side:section.toStation<=center.fromStation?'left':'right',section:section.index,
      from:section.fromStation,to:section.toStation,topY:section.topY,corners:corners(section)
    }))
    plan.portalWings={profile:wingProfile,requestedDrop:wingDrop,nominalWallHeight:nominalHeight,
      wingWallHeight:plan.height,effectiveDrop:nominalHeight-plan.height,
      central:{section:center.index,from:center.fromStation,to:center.toStation,
        topY:center.topY,corners:corners(center)},wings}
  }
  shell.group.name=plan.kind=kind
  plan.gates=[]
  if(gate==='none'&&roof==='none')return shell
  const f=workshop(kind,[{x:-1,z:0},{x:1,z:0}],options,heightAt)
  f.plan.axisLength=plan.length
  f.plan.fasteners=[]
  const reversed=plan.side==='left'
  const first=reversed?p.to:p.from,last=reversed?p.from:p.to
  const chord=axis(first,last)
  if(roof==='clay')plan.canopy=portalRoof(f,chord,p,plan.sections[p.section])
  if(gate==='none'){
    f.plan.gates=[]
    attach(shell,f.finish())
    return shell
  }
  const jambs=plan.parts.filter(m=>m.role==='jamb'&&m.section===p.section)
  const support=right=>{
    const onRight=right!==reversed
    const masonry=jambs.filter(b=>(b.stationStart>p.center)===onRight)
    const s=right?p.width+.08:-.08
    const [x,,z]=chord.pos(s,0)
    return {x,z,groundY:p.sillY,size:.16,id:masonry[0].id,masonry}
  }
  const a=support(false),b=support(true)
  const bay={a,b,frame:axis(a,b),span:p.width+.16,slope:0,maxAngle:90}
  const settings={gate,door,gateAt:p.center,gateAngle,secondAngle,gateWidth:p.width,height:p.springY-p.sillY-.12,springY:p.springY}
  fanlight(f,chord,p)
  lining(f,chord,p,gate==='double'?2:1)
  const opening=emitGate(f,settings,bay,{at:p.center},doorFrame)
  f.plan.gates=[opening]
  for(const pin of f.plan.fasteners) {
    const post=pin.support===a.id?a:b
    const level=pin.position.y-.056
    pin.support=(post.masonry.find(m=>m.bottomY<=level&&m.topY>=level)??post.masonry.at(-1)).id
  }
  const hardware=f.finish()
  measureClearance(hardware.group,hardware.plan,heightAt)
  attach(shell,hardware)
  return shell
}
