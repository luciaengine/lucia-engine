import {BufferGeometry,Float32BufferAttribute} from 'three'
import {circle,paintOf} from '../geometry.js'
import {finishes} from '../materials.js'
import {collectionOf} from '../plan.js'

// Core street fixtures only. src/street.js adds the collection kinds, so the
// lazy loader can build a core fixture without any supplemental geometry.
const both=[-1,1]
const darkGreen=0x304f43
const postRed=0x873f31
const oldYellow=0xe3bd52
const rect=(w,h)=>[[-w/2,-h/2],[w/2,-h/2],[w/2,h/2],[-w/2,h/2]]

function roundedRect(w,h,r=.025,n=5){
  const points=[]
  for(const [cx,cy,start] of [[w/2-r,h/2-r,0],[-w/2+r,h/2-r,90],[-w/2+r,-h/2+r,180],[w/2-r,-h/2+r,270]]){
    for(let i=0;i<=n;i++){
      const a=(start+i*90/n)*Math.PI/180
      points.push([cx+r*Math.cos(a),cy+r*Math.sin(a)])
    }
  }
  return points
}

const cyl=(b,id,slot,a,c,r,o={})=>b.rod(id,slot,a,c,r,o)
const panel=(b,id,color,at,w,h,d=.012,o={})=>b.plate(id,color,roundedRect(w,h,Math.min(.025,w*.08,h*.08)),d,{...o,at})
const arcWarp=radius=>(x,y,z)=>{
  const r=radius+z
  return [x,y,Math.sqrt(Math.max(.000001,r*r-x*x))]
}
// Curved sheet on a round body, cut in columns so its faces follow the curve.
// A plain extrusion only has corners and would run as a chord inside the shell.
function arcPlate(b,id,slot,y,width,height,radius,depth=.008,{x:shift=0,round=Math.min(.02,width*.08,height*.08),...o}={}){
  const warp=arcWarp(radius),n=b.detail(20,12,6),m=b.detail(4,3,2),positions=[],uv=[],index=[],xs=[]
  const corner=width/2-round
  for(let i=0;i<=m;i++)xs.push(-width/2+round*(1-Math.cos(i/m*Math.PI/2)))
  for(let i=1;i<n;i++)xs.push(-corner+2*corner*i/n)
  for(let i=m;i>=0;i--)xs.push(width/2-round*(1-Math.cos(i/m*Math.PI/2)))
  if(!round)xs.splice(0,xs.length,...Array.from({length:n+1},(_,i)=>width*(i/n-.5)))
  const half=x=>height/2-round+Math.sqrt(Math.max(0,round*round-Math.max(0,Math.abs(x)-corner)**2))
  const front=depth/2,back=-front
  const quad=(a,c,d,e)=>{
    const at=positions.length/3
    for(const [px,py,pz] of [a,c,d,e]){positions.push(...warp(px+shift,py,pz));uv.push(px/.64,py/.64)}
    index.push(at,at+1,at+2,at,at+2,at+3)
  }
  for(let i=1;i<xs.length;i++){
    const l=xs[i-1],r=xs[i],L=half(l),R=half(r)
    quad([l,-L,front],[r,-R,front],[r,R,front],[l,L,front])
    quad([r,-R,back],[l,-L,back],[l,L,back],[r,R,back])
    quad([l,L,front],[r,R,front],[r,R,back],[l,L,back])
    quad([r,-R,front],[l,-L,front],[l,-L,back],[r,-R,back])
  }
  const l=xs[0],r=xs.at(-1),L=half(l),R=half(r)
  quad([l,-L,back],[l,-L,front],[l,L,front],[l,L,back])
  quad([r,-R,front],[r,-R,back],[r,R,back],[r,R,front])
  const g=new BufferGeometry()
  g.setAttribute('position',new Float32BufferAttribute(positions,3))
  g.setAttribute('uv',new Float32BufferAttribute(uv,2))
  g.setIndex(index)
  g.computeVertexNormals()
  b.add(id,slot,g,{...o,at:[0,y,0]})
}

function emitWireBin(b,plan){
  const steel='zinc',edge=.235
  for(const x of [-edge,edge])for(const z of [-edge,edge]){
    cyl(b,'cage.corner','steel',[x,.012,z],[x,.82,z],.012,{n:10})
    b.ball('cage.cap','steel',[x,.82,z],.016,{n:8})
    b.box('mount.foot','steel',[x,.025,z],[.07,.05,.07],{radius:.01})
  }
  for(const y of [.045,.82]){
    for(const z of [-edge,edge])cyl(b,'cage.rail','steel',[-edge,y,z],[edge,y,z],.009,{n:8})
    for(const x of [-edge,edge])cyl(b,'cage.rail','steel',[x,y,-edge],[x,y,edge],.009,{n:8})
  }
  const count=b.detail(6,4,2)
  for(const z of [-.222,.222]){
    for(let i=1;i<count;i++){
      const x=-.19+i*.38/count
      cyl(b,'wire.front.vertical',steel,[x,.07,z],[x,.80,z],.0035,{n:6})
    }
    for(let i=1;i<count;i++){
      const y=.08+i*.72/count
      cyl(b,'wire.front.horizontal',steel,[-.226,y,z],[.226,y,z],.0035,{n:6})
    }
  }
  for(const x of [-.222,.222]){
    for(let i=1;i<count;i++){
      const z=-.19+i*.38/count
      cyl(b,'wire.side.vertical',steel,[x,.07,z],[x,.80,z],.0035,{n:6})
    }
    for(let i=1;i<count;i++){
      const y=.08+i*.72/count
      cyl(b,'wire.side.horizontal',steel,[x,y,-.226],[x,y,.226],.0035,{n:6})
    }
  }
  panel(b,'label.backing','paint',[0,.746,.242],.36,.14,.012,{color:finishes.pine})
  for(const s of both)b.ball('label.fastener','brass',[s*.177,.746,.25],.005,{n:8})
  b.lathe('pullout.liner','zinc',[[0,.075],[.157,.075],[.172,.095],[.177,.61],[.181,.64],[.169,.64],[.165,.61],[.164,.12],[0,.12]],{n:b.detail(36,22,12),rig:'insert'})
  b.ring('pullout.rim','steel',[0,.638,0],.178,.009,{rig:'insert'})
  for(const s of both){
    cyl(b,'insert.handle.post','steel',[s*.12,.62,.15],[s*.12,.72,.15],.008,{rig:'insert',n:8})
  }
  cyl(b,'insert.handle','steel',[-.12,.72,.15],[.12,.72,.15],.009,{rig:'insert',n:8})
  b.box('insert.grip','rubber',[0,.72,.15],[.13,.022,.018],{rig:'insert',radius:.006})
  for(const s of both){
    b.box('mount.foot','steel',[s*.20,.025,s*.20],[.085,.05,.085],{radius:.012})
  }
}

function emitAshBin(b,plan){
  const paint=paintOf(plan)
  b.box('pedestal.foot','steel',[0,.025,0],[.17,.05,.17],{radius:.018})
  cyl(b,'pedestal','steel',[0,.05,0],[0,.68,0],.038,{n:16})
  b.box('mount.bracket','steel',[0,.68,-.08],[.23,.07,.18],{radius:.014})
  for(const s of both){
    b.box('mount.ear','steel',[s*.12,.79,-.08],[.035,.20,.045],{radius:.008})
    cyl(b,'hinge.pin','brass',[s*.125,.93,-.10],[s*.125,.93,-.045],.012,{n:10})
  }
  b.lathe('ash.body','enamel',[[0,.66],[.12,.66],[.145,.69],[.15,.73],[.15,1.04],[.145,1.07],[.133,1.07],[.132,.74],[0,.74]],{n:b.detail(48,28,12),color:paint})
  b.ring('body.rib.lower','steel',[0,.73,0],.15,.009)
  b.ring('body.rib.upper','steel',[0,1.01,0],.15,.009)
  arcPlate(b,'nameplate','brass',.89,.17,.105,.15,.008)
  arcPlate(b,'ash.slot','rubber',.94,.085,.018,.158,.004)
  b.lathe('lid','enamel',[[0,0],[.156,0],[.158,.012],[.147,.025],[.112,.045],[.07,.060],[0,.066]],{at:[0,1.075,0],rig:'lid',n:b.detail(44,24,12),color:paint})
  b.ring('lid.edge','steel',[0,1.078,0],.155,.008,{rig:'lid'})
  b.box('lid.handle','steel',[0,1.142,.02],[.105,.025,.045],{rig:'lid',radius:.012})
  b.box('hinge.bridge','steel',[0,.925,-.12],[.10,.04,.07],{radius:.009})
}

function emitDustbin(b,plan){
  const enamel=paintOf(plan)
  const profile=[[0,.055],[.245,.055],[.263,.08],[.267,.13],[.274,.62],[.282,.69],[.286,.72],[.266,.72],[.258,.68],[.255,.15],[.235,.11],[0,.11]]
  b.lathe('can.shell','zinc',profile,{n:b.detail(60,32,14)})
  for(const [id,y,r,t] of [['bottom',.13,.266,.012],['waist',.38,.272,.009],['shoulder',.64,.276,.011],['rolled.rim',.72,.277,.012]])b.ring('bead.'+id,'steel',[0,y,0],r,t)
  b.ring('enamel.band','enamel',[0,.48,0],.274,.006,{color:enamel})
  for(const s of both){
    b.box('handle.mount','steel',[s*.267,.66,0],[.035,.07,.09],{radius:.009})
    b.tube('bail.handle','steel',[[s*.27,.66,-.075],[s*.315,.64,-.075],[s*.33,.68,-.075],[s*.33,.78,-.075],[s*.30,.80,-.075],[s*.27,.77,-.075]],.009,{steps:b.detail(30,18,8),sides:b.detail(8,6,4)})
    for(const t of both)b.box('foot','steel',[s*.18,.022,t*.18],[.105,.044,.105],{radius:.012})
  }
  arcPlate(b,'municipal.badge','enamel',.42,.21,.12,.271,.008,{color:darkGreen})
  for(const s of both)b.ball('badge.rivet','brass',[s*.105,.42,Math.sqrt(.275*.275-.105*.105)+.003],.005,{n:8})
  b.lathe('lid','zinc',[[0,0],[.284,0],[.29,.012],[.28,.026],[.25,.043],[.19,.058],[.12,.067],[.055,.073],[0,.074]],{at:[0,.735,0],rig:'lid',n:b.detail(56,30,12)})
  b.ring('lid.rim','steel',[0,.74,0],.285,.009,{rig:'lid'})
  b.ball('lid.knob','steel',[0,.81,.055],[.027,.023,.027],{rig:'lid',n:b.detail(12,8,6)})
  for(const s of both)cyl(b,'lid.hinge','steel',[s*.20,.735,-.24],[s*.20,.755,-.24],.012,{rig:'lid',n:10})
}

function emitMailbox(b,plan){
  const red=finishes.oxblood??postRed
  b.box('foot.plate','steel',[0,.025,0],[.20,.05,.20],{radius:.02})
  cyl(b,'support.post','steel',[0,.05,0],[0,.57,0],.052,{n:16})
  b.lathe('pillar.shell','enamel',[[0,.51],[.17,.51],[.205,.55],[.211,.61],[.211,1.18],[.224,1.23],[.214,1.27],[.18,1.29],[0,1.29]],{n:b.detail(56,30,12),color:red})
  b.ring('base.collar','brass',[0,.58,0],.21,.012)
  b.ring('shoulder.trim','brass',[0,1.20,0],.219,.009)
  b.lathe('crown','enamel',[[0,1.24],[.222,1.24],[.228,1.27],[.205,1.29],[.176,1.35],[.132,1.395],[.07,1.414],[0,1.414]],{n:b.detail(48,26,12),color:red})
  b.ring('crown.seam','brass',[0,1.28,0],.213,.007)
  arcPlate(b,'slot.shadow','rubber',1.045,.24,.022,.211,.004)
  for(const s of both){
    arcPlate(b,'slot.bezel','brass',1.045+s*.0255,.30,.027,.211,.008)
    arcPlate(b,'slot.bezel','brass',1.045,.024,.024,.211,.008,{x:s*.138,round:0})
  }
  arcPlate(b,'letter.flap','enamel',1.055,.30,.065,.211,.014,{rig:'flap',color:red})
  arcPlate(b,'flap.grip','brass',1.022,.095,.014,.223,.004,{rig:'flap'})
  b.box('slot.weatherhood','enamel',[0,1.095,.224],[.32,.018,.045],
    {rig:'flap',rot:[.18,0,0],radius:.006,color:red})
  b.box('slot.weatherhood.lip','brass',[0,1.078,.246],[.32,.008,.008],
    {rig:'flap',radius:.004})
  arcPlate(b,'service.plate','enamel',.84,.36,.16,.211,.012,{color:darkGreen})
  arcPlate(b,'collection.door','enamel',.65,.34,.27,.211,.012,{color:red})
  arcPlate(b,'collection.recess','rubber',.64,.26,.19,.217,.004)
  b.ball('lock','brass',[.123,.65,Math.sqrt(.217*.217-.123*.123)+.006],.012,{n:10})
}

function emitBikeRack(b,plan){
  // Two independent wheel channels. The +Z ends remain completely open.
  for(const s of both){
    const center=s*.43
    for(const side of both){
      const x=center+side*.048
      cyl(b,'wheel.rail','steel',[x,.012,-.43],[x,.012,.43],.012,{n:8})
      cyl(b,'wheel.stop','steel',[x,.018,-.43],[x,.22,-.43],.012,{n:8})
      b.box('mount.plate','steel',[x,.0125,-.34],[.10,.025,.09],{radius:.008})
    }
  }
  // One high locking hoop lives between the wheel channels. The two tire and
  // fork paths contain only low wheel rails: their +Z entries have no crossbar.
  const lockU=[[-.20,.02,-.18],[-.20,.62,-.18],[-.18,.72,-.18],[-.12,.77,-.18],[.12,.77,-.18],[.18,.72,-.18],[.20,.62,-.18],[.20,.02,-.18]]
  b.tube('centre.locking.hoop','steel',lockU,.016,{steps:b.detail(38,22,10),sides:b.detail(12,8,5)})
  for(const x of [-.20,.20])b.box('centre.hoop.foot','steel',[x,.02,-.18],[.09,.04,.10],{radius:.009})
  for(const s of both){
    cyl(b,'outer.longitudinal','steel',[s*.70,.016,-.43],[s*.70,.016,.43],.014,{n:8})
    for(const z of [-.43,.43])b.box('outer.mount','steel',[s*.70,.02,z>0?z-.04:z],[.09,.04,.09],{radius:.01})
  }
  cyl(b,'rear.crossbar','steel',[-.70,.022,-.43],[.70,.022,-.43],.016,{n:8})
}

function emitBikeHoop(b,plan){
  const width=plan.measures.width
  // Constant-radius mandrel bends leave a straight, level locking rail.
  const path=[[-width/2,.018,0]]
  const steps=b.detail(12,7,4)
  for(const s of both) for(let j=0;j<=steps;j++){
    const a=(s<0?j:steps-j)*Math.PI/(2*steps)
    path.push([s*(width/2-.14+.14*Math.cos(a)),.68+.14*Math.sin(a),0])
  }
  path.push([width/2,.018,0])
  b.tube('sheffield.hoop','steel',path,plan.measures.pipeRadius,{steps:b.detail(64,36,22),sides:b.detail(14,10,6),wear:(x,y)=>y>.68?.49:.18,dirt:(x,y)=>y<.15?.54:.12})
  for(const s of both){
    const x=s*width/2
    for(const y of [.57,.625]) b.lathe('reflector.'+y,'enamel',
      [[.018,y],[.0195,y+.002],[.0195,y+.039],[.018,y+.041]],
      {at:[x,0,0],color:y===.57?0xb34827:0xe9e4ca,n:b.detail(20,12,8),wear:.27})
    b.box('foot.plate','steel',[x,.009,0],[.14,.018,.16],{radius:.006,dirt:.35})
    b.lathe('weld.socket','steel',[[.035,.017],[.035,.023],[.026,.029],[.024,.082],[.021,.086],[.017,.086]],
      {at:[x,0,0],n:b.detail(24,14,8),dirt:.32})
    b.ring('weld.bead','steel',[x,.025,0],.032,.003,{n:b.detail(24,12,8),sides:5,dirt:.48})
    for(const z of [-.055,.055]) {
      b.rod('washer','zinc',[x,.018,z],[x,.022,z],.016,{n:b.detail(18,10,6)})
      b.rod('mount.bolt','steel',[x,.022,z],[x,.034,z],.011,{n:6,wear:.41})
      if(!b.far)b.rod('stud','zinc',[x,.034,z],[x,.037,z],.006,{n:10,wear:.47})
    }
  }
}

function emitBollard(b,plan){
  const black=0x343936
  b.lathe('cast.stem','enamel',[[0,0],[.115,0],[.132,.035],[.125,.065],[.094,.10],[.075,.14],[.074,.66],[.083,.70],[.092,.73],[.088,.77],[.064,.81],[0,.82]],{n:b.detail(56,30,12),color:black})
  b.ring('base.bead','steel',[0,.055,0],.119,.012)
  b.ring('neck.ring','brass',[0,.68,0],.079,.006)
  b.ring('cap.seam','steel',[0,.735,0],.087,.008)
  b.lathe('cap','enamel',[[0,.74],[.087,.74],[.085,.77],[.066,.80],[.04,.82],[0,.83]],{n:b.detail(40,22,10),color:black})
  for(const s of both)for(const t of both)b.ball('foot.bolt','brass',[s*.078,.018,t*.078],.009,{n:8})
}

function emitPosterStand(b,plan){
  const boardColor=paintOf(plan)
  panel(b,'poster.backboard','wood',[0,1.31,.164],.79,1.10,.04,{color:boardColor,radius:.012})
  for(const s of both){
    cyl(b,'frame.side','steel',[s*.405,.72,.195],[s*.405,1.91,.195],.022,{n:12})
    cyl(b,'frame.rear.side','steel',[s*.38,.10,-.21],[s*.38,1.55,-.17],.018,{n:10})
    cyl(b,'front.leg','steel',[s*.36,.02,.17],[s*.36,.88,.10],.019,{n:10})
    cyl(b,'rear.leg','steel',[s*.38,.02,-.23],[s*.38,.88,.03],.019,{n:10})
    b.box('foot','steel',[s*.37,.02,.01],[.12,.04,.42],{radius:.009})
    cyl(b,'brace','steel',[s*.37,.47,-.13],[s*.37,1.08,.12],.012,{n:8})
  }
  for(const y of [.80,1.82])b.box('frame.crossbar','steel',[0,y,.19],[.84,.045,.045],{radius:.012})
  b.box('paper.clip.top','brass',[0,1.86,.218],[.20,.025,.018],{radius:.008})
  for(const s of both)b.box('paper.clip.side','brass',[s*.37,1.31,.218],[.018,.18,.018],{radius:.006})
  for(const s of both)b.ball('frame.rivet','brass',[s*.39,.82,.22],.008,{n:8})
}

function emitPosterColumn(b,plan){
  const red=finishes.oxblood??postRed
  b.lathe('base.foot','steel',[[0,0],[.48,0],[.52,.04],[.52,.09],[.46,.13],[.43,.20],[.43,.29],[.47,.34],[.50,.38],[.50,.42],[.46,.45],[0,.45]],{n:b.detail(72,38,14)})
  b.lathe('column.shell','enamel',[[0,.40],[.46,.40],[.48,.46],[.49,.53],[.49,2.15],[.50,2.20],[.48,2.25],[.44,2.28],[0,2.28]],{n:b.detail(80,42,16),color:red})
  b.ring('poster.lower.trim','brass',[0,1.02,0],.494,.008)
  b.ring('poster.upper.trim','brass',[0,2.32,0],.49,.011)
  b.lathe('roof.crown','enamel',[[0,2.27],[.49,2.27],[.50,2.32],[.47,2.37],[.40,2.42],[.31,2.46],[.20,2.48],[0,2.48]],{n:b.detail(60,32,14),color:red})
  for(let i=0;i<3;i++){
    const a=Math.PI/3+i*Math.PI*2/3
    const x=Math.sin(a)*.492,z=Math.cos(a)*.492
    cyl(b,'panel.divider','brass',[x,1.05,z],[x,2.16,z],.006,{n:8})
    b.box('panel.corner','brass',[x,1.05,z],[.025,.035,.025],{rot:[0,a,0],radius:.006})
    b.box('panel.corner','brass',[x,2.16,z],[.025,.035,.025],{rot:[0,a,0],radius:.006})
  }
}

function emitTimetable(b,plan){
  const green=finishes[plan.style.finish]??plan.style.finish
  b.box('base.foot','steel',[0,.035,0],[.19,.07,.19],{radius:.02})
  cyl(b,'post','steel',[0,.07,0],[0,1.16,0],.047,{n:14})
  b.box('lower.bracket','steel',[0,1.12,-.015],[.31,.10,.20],{radius:.02})
  b.box('case.back','enamel',[0,1.58,-.005],[.54,.99,.10],{color:green,radius:.035})
  b.box('case.side','enamel',[-.25,1.58,.105],[.045,.96,.25],{color:green,radius:.014})
  b.box('case.side','enamel',[.25,1.58,.105],[.045,.96,.25],{color:green,radius:.014})
  const outer=roundedRect(.47,.91,.025)
  const hole=roundedRect(.405,.82,.017)
  b.plate('case.front.frame','enamel',outer,.032,{at:[0,1.58,.194],holes:[hole],color:green,bevel:.001})
  b.plate('schedule.glass','window',roundedRect(.402,.817,.014),.006,{at:[0,1.58,.212]})
  b.box('rain.hood','enamel',[0,2.11,.12],[.64,.055,.44],{color:green,radius:.018})
  b.box('rain.hood.lip','steel',[0,2.078,.31],[.60,.022,.035],{radius:.008})
  b.box('lower.plinth','steel',[0,1.04,.05],[.48,.12,.22],{radius:.018})
  for(const s of both){
    b.box('case.screw','brass',[s*.235,2.02,.22],[.014,.028,.018],{radius:.005})
    cyl(b,'post.collaring','brass',[s*.055,1.16,0],[s*.055,1.20,0],.007,{n:8})
  }
}

function emitStopSign(b,plan){
  const center=plan.measures.signCenter
  const locality=plan.measures.nameCenter
  const yellow=oldYellow
  cyl(b,'sign.post','steel',[0,0,0],[0,2.12,0],.028,{n:12})
  b.box('post.base','steel',[0,.025,0],[.12,.05,.12],{radius:.012})
  b.plate('yellow.roundel','enamel',circle(.26,48),.022,{at:center,color:yellow,bevel:.002})
  const border=Array.from({length:48},(_,i)=>{
    const a=i*Math.PI*2/48
    return [.257*Math.cos(a),center[1]+.257*Math.sin(a),center[2]+.015]
  })
  b.tube('green.roundel','enamel',border,.015,{closed:true,steps:b.detail(144,72,48),sides:b.detail(10,7,5),color:darkGreen})
  for(const s of both)b.rod('sign.clamp','steel',[s*.20,1.57,-.045],[s*.20,1.65,.045],.009,{n:8})
  b.box('lower.name.rail','enamel',[locality[0],locality[1],locality[2]+.002],[.50,.24,.055],{radius:.018,color:finishes.pine??darkGreen})
  for(const s of both)b.box('name.rivet','brass',[locality[0]+s*.205,locality[1],locality[2]+.032],[.012,.012,.008],{radius:.004})
}

function emitNewsBox(b,plan){
  const paint=paintOf(plan)
  b.box('base.plate','steel',[0,.025,0],[.32,.05,.27],{radius:.018})
  cyl(b,'stand','steel',[0,.05,0],[0,.26,0],.063,{n:16})
  b.box('cabinet','enamel',[0,.80,0],[.54,1.27,.42],{color:paint,radius:.045})
  b.box('top.crown','steel',[0,1.46,0],[.58,.07,.46],{radius:.028})
  b.box('header','enamel',[0,1.30,.216],[.49,.23,.024],{color:paint,radius:.02})
  // Recessed display glazing and an inset surround leave a real metal frame.
  b.box('display.recess','rubber',[0,.96,.215],[.45,.49,.014],{radius:.035})
  b.plate('display.glass','window',roundedRect(.408,.445,.024),.006,{at:[0,.96,.225]})
  for(const s of both){
    b.rod('window.retainer','brass',[s*.218,.69,.22],[s*.218,1.22,.22],.009,{n:8})
    b.box('coin.mount','steel',[s*.145,.54,.225],[.055,.12,.025],{radius:.009})
  }
  b.box('coin.slot','rubber',[.145,.56,.241],[.035,.009,.006],{radius:.003})
  b.box('coin.return','steel',[.145,.50,.235],[.057,.025,.018],{radius:.006})
  b.box('issue.opening','rubber',[0,.39,.218],[.35,.055,.012],{radius:.01})
  b.box('delivery.hatch','enamel',[0,.345,.232],[.39,.19,.024],{rig:'hatch',color:paint,radius:.018})
  b.box('hatch.handle','brass',[0,.36,.25],[.085,.018,.01],{rig:'hatch',radius:.006})
  for(const s of both){
    b.box('hatch.hinge','steel',[s*.16,.45,.216],[.035,.025,.05],{radius:.007})
    b.box('side.rib','steel',[s*.266,.80,0],[.018,.96,.25],{radius:.006})
  }
  for(const s of both)for(const t of both)b.box('base.bolt','brass',[s*.12,.052,t*.095],[.025,.012,.025],{radius:.005})
}

function emitPhoneBooth(b,plan){
  const yellow=oldYellow
  b.box('floor.base','steel',[0,.035,0],[1.04,.07,.94],{color:0x5d5c4d,radius:.025})
  b.box('threshold','enamel',[0,.085,.45],[.96,.07,.105],{color:yellow,radius:.012})
  // Painted cast-metal corner posts and a broad, ribbed rain crown.
  for(const x of [-.48,.48])for(const z of [-.43,.43]){
    cyl(b,'corner.post','enamel',[x,.11,z],[x,2.27,z],.027,{n:14,color:yellow})
    b.ring('post.collar','steel',[x,.18,z],.031,.006)
  }
  for(const y of [.14,.27,.84,2.17,2.25]){
    const width=y===.14?.96:.92,depth=y===.14?.86:.82
    for(const z of [-.43,.43])cyl(b,'perimeter.rail','enamel',[-width/2,y,z],[width/2,y,z],y===2.17?.027:.018,{n:10,color:yellow})
    for(const x of [-.46,.46])cyl(b,'perimeter.rail','enamel',[x,y,-depth/2],[x,y,depth/2],y===2.17?.027:.018,{n:10,color:yellow})
  }
  b.box('roof.crown','enamel',[0,2.32,0],[1.08,.13,1.0],{color:yellow,radius:.055})
  b.box('roof.drip','steel',[0,2.245,.01],[1.10,.025,1.015],{radius:.012})
  // Rear fixed glazing sits inside the yellow frame.
  b.plate('rear.glass','window',roundedRect(.84,1.80,.018),.007,{at:[0,1.225,-.429]})
  for(const s of both){
    b.plate('side.glass','window',roundedRect(.76,1.80,.018),.007,{at:[s*.477,1.225,0],rot:[0,s*Math.PI/2,0]})
    b.box('side.kick','enamel',[s*.471,.20,0],[.03,.22,.79],{color:yellow,radius:.01})
  }
  // The door swings outward from the left jamb. The tall window sits in a
  // four-sided yellow frame with a solid lower kick plate and real hinge barrels.
  b.rod('door.stile.left','enamel',[-.437,.16,.45],[-.437,2.15,.45],.020,{rig:'door',n:12,color:yellow})
  b.rod('door.stile.right','enamel',[.437,.16,.45],[.437,2.15,.45],.020,{rig:'door',n:12,color:yellow})
  for(const y of [.17,.39,2.14])b.rod('door.rail','enamel',[-.437,y,.45],[.437,y,.45],.019,{rig:'door',n:10,color:yellow})
  b.plate('door.glass','window',roundedRect(.80,1.64,.012),.007,{at:[0,1.26,.45],rig:'door'})
  b.box('door.kick','enamel',[0,.265,.463],[.82,.21,.03],{rig:'door',color:yellow,radius:.008})
  for(const y of [.31,1.07,1.98]){
    cyl(b,'door.hinge.pin','brass',[-.455,y-.055,.49],[-.455,y+.055,.49],.010,{n:10})
    b.box('door.hinge.jamb','steel',[-.475,y,.45],[.05,.10,.08],{radius:.006})
    b.box('door.hinge.leaf','steel',[-.435,y,.46],[.07,.08,.014],{rig:'door',radius:.004})
  }
  b.box('door.handle.plate','steel',[.37,1.04,.472],[.055,.22,.025],{rig:'door',radius:.012})
  b.rod('door.handle','brass',[.355,1.00,.50],[.355,1.12,.50],.012,{rig:'door',n:10})
  panel(b,'telefon.sign','enamel',[0,2.05,.50],.46,.13,.025,{color:yellow,radius:.025})
  // A sturdy bakelite desk phone on the rear wall, with hooks, rotary dial,
  // handset and a short coiled cord. Its face looks into the booth (+Z).
  b.box('telephone.backplate','enamel',[0,1.45,-.365],[.42,.62,.10],{color:darkGreen,radius:.025})
  for(const s of both)for(const y of [1.19,1.71]){
    b.rod('telephone.mount.stud','steel',[s*.17,y,-.436],[s*.17,y,-.414],.009,{n:8})
    b.ball('telephone.mount.washer','brass',[s*.17,y,-.435],.014,{n:10})
  }
  b.box('telephone.housing','steel',[0,1.43,-.300],[.31,.43,.075],{radius:.028})
  b.plate('telephone.face','enamel',roundedRect(.25,.34,.026),.012,{at:[0,1.43,-.255],color:0xc9c3aa})
  b.ring('dial.outer','brass',[0,1.37,-.246],.092,.009,{sides:8,n:b.detail(40,22,12),rot:[Math.PI/2,0,0]})
  b.ring('dial.inner','steel',[0,1.37,-.243],.051,.005,{sides:8,n:b.detail(36,20,10),rot:[Math.PI/2,0,0]})
  for(let i=0;i<10;i++){
    const a=-Math.PI*.78+i*(Math.PI*1.56/9)
    const x=.068*Math.cos(a),y=1.37+.068*Math.sin(a)
    b.ring('dial.finger.rim','brass',[x,y,-.232],.013,.002,
      {sides:8,n:b.detail(20,14,9),rot:[Math.PI/2,0,0]})
    b.ball('dial.hole','rubber',[x,y,-.235],.009,{n:8})
  }
  b.ball('dial.hub','brass',[0,1.37,-.235],[.025,.025,.009],{n:12})
  for(const x of [-.14,.14])b.box('receiver.hook','brass',[x,1.63,-.25],[.06,.018,.05],{radius:.008})
  b.tube('handset','rubber',[[-.18,1.64,-.255],[-.23,1.67,-.255],[-.24,1.79,-.255],[-.19,1.82,-.255],[0,1.84,-.255],[.19,1.82,-.255],[.24,1.79,-.255],[.23,1.67,-.255],[.18,1.64,-.255]],.018,{steps:b.detail(36,22,12),sides:b.detail(12,8,5)})
  for(const s of both){
    b.ball('receiver.bakelite.cup','rubber',[s*.235,1.67,-.255],[.044,.039,.036],{n:b.detail(16,10,7)})
    b.ring('receiver.cup.rim','steel',[s*.235,1.67,-.255],.040,.004,
      {sides:8,n:b.detail(24,16,10),rot:[0,0,-s*Math.PI/2]})
  }
  const coil=Array.from({length:49},(_,i)=>{
    const t=i/48,a=t*Math.PI*2*5
    return [.205+.028*Math.cos(a),1.65-.18*t,-.255+.028*Math.sin(a)]
  })
  b.tube('cord.coil','rubber',coil,.004,{steps:b.detail(180,100,48),sides:b.detail(7,5,4)})
  b.ball('cord.gland','steel',[.151,1.47,-.255],.012,{n:10})
  b.tube('cord.lower.lead','rubber',[[.151,1.47,-.255],[.163,1.47,-.255],[.18,1.46,-.258],[.205,1.46,-.26],[.233,1.47,-.255]],.005,{steps:b.detail(20,14,8),sides:b.detail(8,6,4)})
  b.box('coin.slot','rubber',[.09,1.55,-.237],[.08,.012,.008],{radius:.004})
  b.box('coin.return','steel',[.09,1.50,-.234],[.08,.025,.014],{radius:.007})
  for(const s of both)b.box('roof.rib','steel',[s*.39,2.32,0],[.018,.14,.94],{radius:.007})
}

function emitHandPump(b,plan){
  const green=finishes[plan.style.finish]??plan.style.finish
  // With the paint gone only bare cast iron under a film of rust is left.
  if (plan.style.wear>=.8) {
    const add=b.add
    b.add=(id,slot,geo,o)=>slot==='enamel'||slot==='steel'?add.call(b,id,'iron',geo,{...o,color:id==='outlet.bore'?0x231e14:0x584a3e}):add.call(b,id,slot,geo,o)
  }
  b.box('foot.plate','steel',[0,.025,0],[.44,.05,.44],{radius:.03})
  for(const x of [-.17,.17])for(const z of [-.17,.17]){
    cyl(b,'mount.bolt','steel',[x,.049,z],[x,.071,z],.012,{n:6})
    if(!b.far)b.ring('mount.washer','brass',[x,.053,z],.014,.003,{n:12,sides:4})
  }
  b.lathe('pump.body','enamel',[[0,.049],[.18,.049],[.194,.065],[.205,.10],[.203,.118],[.18,.16],[.145,.195],
    [.125,.23],[.115,.28],[.11,.35],[.105,1.12],[.13,1.20],[.158,1.236],[.16,1.245],[.15,1.45],[.10,1.47],[0,1.47]],{n:b.detail(80,40,16),color:green})
  b.ring('base.flange','steel',[0,.12,0],.195,.014)
  b.ring('barrel.rib.lower','steel',[0,.39,0],.108,.009)
  b.ring('barrel.rib.upper','steel',[0,1.11,0],.111,.010)
  b.lathe('head.cap','enamel',[[0,1.452],[.1535,1.452],[.157,1.458],[.157,1.476],[.154,1.485],
    [.13,1.52],[.11,1.538],[.09,1.55],[.064,1.558],[.04,1.56],[0,1.56]],{n:b.detail(72,32,14),color:green})
  b.ring('head.gasket','iron',[0,1.45,0],.148,.005)
  // Threaded inspection plug in a cast boss on the side of the cylinder.
  if(!b.far){
    const port=(id,slot,x,X,r,n,color)=>cyl(b,id,slot,[-x,1.347,0],[-X,1.347,0],r,{n,color})
    port('plug.boss','enamel',.143,.161,.051,b.detail(48,24,12),green)
    port('plug.seat','steel',.161,.165,.04,b.detail(40,20,10))
    port('plug.hex','brass',.165,.178,.028,6)
  }
  // Swan-neck outlet: pipe bore remains open at the projecting mouth.
  const at=plan.measures.spout,axis=[0,-.96,.28]
  b.tube('outlet.pipe','steel',[[0,1.08,0],[0,1.13,.15],[0,1.18,.29],[0,1.167,.388],[0,1.129,.4215],at],.024,
    {steps:b.detail(44,22,10),sides:b.detail(32,16,8),dirt:(x,y,z)=>z>.39?.47:.19})
  b.lathe('outlet.lip','brass',[[.022,-.031],[.025,-.03],[.025,-.012],[.029,-.009],[.03,-.004],[.028,.002],
    [.018,.002],[.017,-.004],[.018,-.028],[.022,-.031]],{axis,at,n:b.detail(24,16,10),wear:.63})
  cyl(b,'outlet.bore','steel',[0,1.1288,.4216],[0,1.124,.423],.0178,{n:24,color:0x231e14})
  b.lathe('outlet.flange','enamel',[[.047,-.034],[.054,-.02],[.055,0],[.052,.008],[.034,.015],[.03,.024],[.024,.024],[.023,-.034]],
    {axis:[0,.32,.948],at:[0,1.12,.114],color:green})
  if(b.near) {
    for(let i=0;i<16;i++){
      const a=i*Math.PI/8,x=Math.cos(a),z=Math.sin(a)
      b.tube('barrel.flute.'+i,'enamel',[[.111*x,.394,.111*z],[.109*x,.488,.109*z],[.105*x,1.039,.105*z]],
        .004,{steps:5,sides:6,color:green,wear:.21})
    }
    for(let j=0;j<2;j++) {
      b.ring('grip.band','brass',[0,1.58,-.711-j*.144],.041,.0026,{rig:'lever',axis:[0,0,1],n:36,sides:6})
      for(const s of both)cyl(b,'lever.lock','steel',[s*.051,1.58,-.135-j*.043],[s*.061,1.58,-.135-j*.043],.009,{rig:'lever',n:6})
    }
  }
  cyl(b,'lever.pivot','steel',[-.149,1.58,-.04],[.149,1.58,-.04],.024,{n:16})
  b.box('lever.socket','steel',[0,1.58,-.133],[.105,.072,.15],{rig:'lever',radius:.012})
  cyl(b,'lever.collar','enamel',[-.056,1.58,-.04],[.056,1.58,-.04],.045,{rig:'lever',n:20,color:green})
  for(const s of both){
    b.box('lever.yoke','steel',[s*.085,1.58,-.035],[.05,.16,.11],{radius:.012})
    cyl(b,'pivot.boss','brass',[s*.11,1.58,-.04],[s*.14,1.58,-.04],.035,{n:16})
    cyl(b,'pivot.bolt','steel',[s*.145,1.58,-.04],[s*.153,1.58,-.04],.016,{n:12})
  }
  cyl(b,'lever.arm','steel',[0,1.58,-.04],[0,1.58,-.80],.023,{rig:'lever',n:b.detail(32,16,10)})
  // Turn the handle and its pommel on the same centre as the brass bands.
  const grip={rig:'lever',axis:[0,0,-1],at:[0,1.58,0],n:b.detail(48,24,12),color:0x754b2f}
  b.lathe('lever.grip','wood',[[.023,.68],[.036,.68],[.041,.684],[.041,.713],[.038,.73],[.036,.79],[.038,.834],[.041,.852],[.041,.864]],grip)
  b.ring('grip.ferrule','brass',[0,1.58,-.69],.040,.006,{rig:'lever',rot:[Math.PI/2,0,0]})
  b.lathe('grip.end','wood',[[.041,.864],[.046,.875],[.049,.888],[.048,.909],[.043,.926],[.034,.937],[.020,.942],[0,.946]],grip)
}

const emitters={wireBin:emitWireBin,ashBin:emitAshBin,dustbin:emitDustbin,mailbox:emitMailbox,
  bikeRack:emitBikeRack,bikeHoop:emitBikeHoop,bollard:emitBollard,posterStand:emitPosterStand,
  posterColumn:emitPosterColumn,timetable:emitTimetable,stopSign:emitStopSign,newsBox:emitNewsBox,phoneBooth:emitPhoneBooth,handPump:emitHandPump}

export function emit(builder,plan){
  if(plan.family!=='street')throw new RangeError('Expected a street plan')
  const make=!collectionOf(plan.kind)&&Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if(!make)throw new RangeError('Unknown street object '+plan.kind)
  make(builder,plan)
}
