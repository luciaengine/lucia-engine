import { signs, slot, paintOf, profileGrid } from '../geometry.js'
import { sample } from '../math.js'

import { bottle } from '../bottle.js'

export function crate(b,plan) {
  const pine=0xbd905b, stain=0x916138, nail=0x594f42
  const shade=i=>.78+sample(plan.seed,'slat',i)*.32
  const board=(id,at,size,color=pine,o={})=>b.box(id,'wood',at,size,
    {color,radius:.0018,shade:(x,y,z)=>shade(id)*(1-.088*Math.min(1,Math.abs(x)*4)),
      dirt:(x,y,z)=>.074+.52*Math.max(0,(.101-y)/.101)+.19*(Math.abs(x)>.207&&Math.abs(z)>.126),...o})
  for (let j=0;j<5;j++) board('floor.'+j,[0,.025,(j-2)*.064],[.49,.016,.061])
  for (const s of signs) {
    board('runner.'+s,[s*.229,.009,0],[.029,.018,.306],stain)
    for (const f of signs) {
      board('post.'+s+'.'+f,[s*.224,.151,f*.142],[.036,.242,.035],stain)
      if (!b.far) for (const y of [.062,.14,.231]) {
        const name='nail.'+s+'.'+f+'.'+y
        b.rod(name+'.end','steel',[s*.257,y,f*.14],[s*.261,y,f*.14],.0038,{n:8,color:nail})
        b.rod(name+'.side','steel',[s*.225,y,f*.175],[s*.225,y,f*.179],.0038,{n:8,color:nail})
      }
    }
    for (let j=0;j<3;j++) {
      const color=plan.style.repaired&&s>0&&j===1?0xd4ac76:pine
      board('side.'+s+'.'+j,[0,.062+j*.081,s*.169],[.52,.069,.018],color)
      if (j<2) board('end.'+s+'.'+j,[s*.251,.062+j*.081,0],[.018,.069,.322],pine)
    }
    b.plate('handhold.'+s,'wood',[[-.161,.187],[.161,.187],[.161,.272],[-.161,.272]],.018,
      {at:[s*.251,0,0],rot:[0,s*Math.PI/2,0],holes:[slot(plan.measures.gripWidth,.036,0,.227,b.detail(10,6,3))],
        bevel:.0015,color:pine,dirt:(x,y,z)=>Math.abs(z)>.122?.5:.045,wear:(x,y,z)=>Math.abs(z)<.08&&y>.222?.87:.18})
    board('rail.'+s,[0,.266,s*.168],[.489,.014,.02],stain)
    if(!b.far) {
      // A folded zinc return protects the timber at the two bearing ends.
      for (const f of signs) {
        const name='strap.'+s+'.'+f
        b.box(name+'.face','zinc',[s*.2608,.135,f*.135],[.0016,.218,.019],{color:0x96836a,dirt:.35})
        b.box(name+'.heel','zinc',[s*.246,.026,f*.135],[.031,.003,.019],{color:0x75634e})
        for (const y of [.045,.214]) b.rod(name+'.rivet.'+y,'steel',[s*.259,y,f*.135],
          [s*.263,y,f*.135],.0032,{color:0x6a5641,n:7})
      }
    }
    for (const f of signs) {
      // Registration ears are outside the runners of the box above.
      board('stop.'+s+'.'+f,[s*.248,.274,f*.135],[.008,.008,.036],stain)
    }
  }
  for (let j=-1;j<=1;j+=2) board('divider.long.'+j,[0,.078,j*.047],[.483,.09,.005],stain)
  for (let j=-1.5;j<=1.5;j++) board('divider.short.'+j,[j*.09,.078,0],[.005,.09,.3],stain)
  b.rig='returns'
  bottle(b,'return')
}

function backSlat(b,j,y,color) {
  const count=b.detail(18,9,5),r=.004
  const outline=[]
  for(let corner=0;corner<4;corner++) {
    const angle=Math.PI*corner*.5,mid=angle+Math.PI*.25
    for(let i=0;i<3;i++) {
      const t=angle+Math.PI*i/4
      outline.push([Math.sign(Math.cos(mid))*(.038-r)+r*Math.cos(t),
        Math.sign(Math.sin(mid))*(.009-r)+r*Math.sin(t)])
    }
  }
  const station=(x,k)=>outline.map(([dy,dz])=>[x,y+dy*k,.017+dz*k-.019*(1-(x/.23)**2)])
  const rows=[station(-.2445,0),station(-.2445,.93)]
  for(let i=0;i<=count;i++) rows.push(station((i/count-.5)*.484,1))
  rows.push(station(.2445,.93),station(.2445,0))
  const g=profileGrid(rows)
  const {uv}=g.attributes
  for(let i=0;i<uv.count;i++) uv.setXY(i,uv.getY(i),uv.getX(i))
  b.add('back.slat.'+j,'wood',g,{color,wear:(x,h)=>.23+.46*(Math.abs(x)>.216||h>y+.031)})
}

export function foldingChair(b,plan) {
  const color=paintOf(plan),L=plan.measures.halfRail
  const frame={color,wear:.33},pinColor=0x938569,wood=0xb8753b
  // Each pair of rails has its own X plane. The front bearer stays
  // underneath the free edge while the seat swings up at the rear pin.
  for (const [rig,x] of [['outer',.236],['inner',.207]]) {
    b.rig=rig
    for (const s of signs) {
      const a=[s*x,-L,0], z=[s*x,L,0]
      b.rod(rig+'.leg.'+s,'paint',a,z,.0115,frame)
      b.ball(rig+'.toe.'+s,'rubber',a,.014,{color:0x38352a})
      b.rod(rig+'.cap.'+s,'rubber',a,[s*x,-L+.027,0],.0135,{color:0x38352a})
      b.ball(rig+'.head.'+s,'paint',z,.0124,frame)
      if (rig==='outer') {
        b.rod('hinge.pin.'+s,'steel',[.191*s,0,0],[.25*s,0,0],.006,{color:pinColor})
        b.rod('hinge.washer.'+s,'zinc',[.218*s,0,0],[.225*s,0,0],.015)
        b.ball('hinge.head.'+s,'zinc',[.249*s,0,0],[.004,.011,.011],{color:pinColor})
      }
    }
    const y=rig==='outer'?-L+.076:-L+.145
    b.rod(rig+'.stretcher','paint',[-x,y,0],[x,y,0],.008,frame)
    b.rod(rig+'.bearer','paint',[-x,L,0],[x,L,0],.009,frame)
  }
  b.rig='back'
  for (const s of signs) {
    b.rod('back.stile.'+s,'paint',[.235*s,0,0],[.235*s,.364,0],.0115,frame)
    b.ball('back.end.'+s,'paint',[.235*s,.365,0],.0114,frame)
    b.rod('back.bolt.'+s,'steel',[s*.189,0,0],[s*.251,0,0],.006,{color:pinColor})
    if(!b.far) {
      b.plate('back.clevis.'+s,'paint',[[-.018,-.003],[-.012,-.015],[.01,-.015],[.016,-.006],
        [.012,.071],[-.011,.071]],.004,{at:[.222*s,0,0],rot:[0,Math.PI/2,0],...frame})
      b.rod('back.detent.'+s,'steel',[.218*s,.056,0],[.248*s,.056,0],.0042,{n:8,color:pinColor})
      b.ring('back.lock.'+s,'zinc',[.248*s,0,0],.008,.002,{axis:[1,0,0],n:12,sides:5})
      b.rod('back.nut.'+s,'steel',[.249*s,0,0],[.253*s,0,0],.0078,{n:6,color:pinColor})
    }
  }
  for (let j=0;j<2;j++) {
    const y=.267+j*.089
    backSlat(b,j,y,wood)
    for (const s of signs) {
      if(b.near) b.box('back.slot.'+s+'.'+j,'steel',[s*.23,y,.0277],[.006,.001,.00045],
        {rot:[0,0,1.66*sample(s,j)],radius:0,color:0x513b27})
      b.rod('back.screw.'+s+'.'+j,'brass',[s*.23,y,-.009],[s*.23,y,.0275],.0042,{color:pinColor,n:8})
    }
  }
  b.rig='seat'
  for (const s of signs) {
    b.box('seat.runner.'+s,'paint',[s*.176,.016,.227],[.022,.014,.459],{...frame,radius:.003})
    b.rod('seat.hinge.'+s,'paint',[s*.161,0,0],[s*.19,0,0],.0145,frame)
    if(!b.far) {
      b.ring('seat.hinge.pin.'+s,'steel',[s*.19,0,0],.009,.002,{axis:[1,0,0],color:pinColor})
      b.box('seat.catch.'+s,'steel',[.176*s,.001,.459],[.026,.03,.004],{color:pinColor,radius:.0015})
      b.box('seat.catch.tab.'+s,'steel',[.176*s,.018,.438],[.026,.005,.046],{color:pinColor})
      b.box('seat.catch.pad.'+s,'rubber',[.176*s,.005,.453],[.022,.016,.004],{color:0x423e32})
    }
  }
  for (let j=0;j<7;j++) {
    const z=.043+j*.061
    const repaired=plan.style.repaired&&j===5
    b.box('seat.slat.'+j,'wood',[0,.0315,z],[.393,.017,.055],
      {color:repaired?0xd4a56a:wood,radius:.003,wear:j===6?.79:.28,shade:()=>.84+.23*sample(plan.seed,j)})
    if (!b.far) for (const s of signs) {
      if(b.near) b.box('seat.slot.'+s+'.'+j,'steel',[.176*s,.04068,z],[.0058,.00044,.001],
        {color:0x523627,rot:[0,2.1*sample(plan.seed,j,s),0],radius:0})
      b.rod('seat.screw.'+j+'.'+s,'brass',[s*.176,.034,z],[s*.176,.0405,z],.0038,{color:pinColor,n:8})
    }
  }
}
