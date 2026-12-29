import { bend, circle, paintOf, signs, slot } from '../geometry.js'
import { sample } from '../math.js'
import { fruit as makeFruit } from './fruit.js'

const tau=Math.PI*2

export function foldingTable(b,plan) {
  const m=plan.measures,h=m.height,th=m.top,wood=0xa97948,stain=0x785638
  const finish=paintOf(plan)
  b.rig='fixed'
  // Six joined boards make a credible top; the two aprons carry the hinges.
  for (let i=0;i<6;i++) {
    const z=(i-2.5)*(m.width/6)
    b.box('top.plank.'+i,'wood',[0,h-th*.5,z],[m.length-.012,th,m.width/6-.002],
      {color:i%3===0?0xb28753:wood,radius:.0015,wear:.34+sample(plan.seed,'table',i)*.20,
        dirt:(x,y,z)=>.035+Math.max(0,Math.abs(z)/m.width-.28)*.10})
  }
  for (const s of signs) {
    b.box('apron.long.'+s,'wood',[0,h-.064,s*(m.width*.5-.041)],[m.length*.86,.058,.027],{color:stain,radius:.002,wear:.39,dirt:.12})
    b.box('apron.end.'+s,'wood',[s*(m.length*.5-.075),h-.063,0],[.042,.059,m.width*.77],{color:stain,radius:.002,wear:.4,dirt:.12})
    const pin=[s*m.frameX,h-th-.018,0]
    b.plate('hinge.plate.'+s,'steel',[[-.035,-.038],[.035,-.038],[.035,.038],[-.035,.038]],.003,
      {at:[pin[0],pin[1],0],rot:[0,0,0],color:0x77756c,bevel:.001,wear:.48})
    b.rod('hinge.pin.'+s,'steel',[pin[0],pin[1],-.197+s*.035],[pin[0],pin[1],.197+s*.035],.006,{color:0x77756c,n:10,wear:.52})
    for (const z of [-.178+s*.035,.178+s*.035]) b.ball('hinge.head.'+s+'.'+z,'steel',[pin[0],pin[1],z],.008,{color:0xaaa18a,n:10})
  }

  // Each U-frame is hinged on the table's short end. The small fore/aft
  // offsets keep the folded frames in separate planes as they swing inward.
  for (const [s,rig,zOffset] of [
    [-1,'tableLeft',-.035],
    [1,'tableRight',.035],
  ]) {
    b.rig=rig
    const x=s*m.frameX, upperY=h-th-.018
    for (const side of signs) {
      const zFoot=side*m.footZ+zOffset
      const zTop=side*.178+zOffset
      const foot=[x,.012,zFoot],top=[x,upperY,zTop]
      b.rod('leg.'+side,'paint',foot,top,.015,{end:.013,color:finish,wear:.35})
      b.rod('leg.cap.'+side,'rubber',[x,.001,zFoot],[x,.018,zFoot],.017,{color:0x39362f})
      b.ball('leg.joint.'+side,'steel',[x,upperY-.02,zTop],.018,{color:0x858176,n:10})
    }
    b.rod('crossbar.upper','paint',[x,upperY-.025,-.18+zOffset],[x,upperY-.025,.18+zOffset],.012,{color:finish})
    b.rod('crossbar.lower','paint',[x,.28,-.228+zOffset],[x,.28,.228+zOffset],.011,{color:finish})
    b.rod('brace.left','steel',[x,.29,-.215+zOffset],[x,.51,-.092+zOffset],.006,{color:0x79796e})
    b.rod('brace.right','steel',[x,.29,.215+zOffset],[x,.51,.092+zOffset],.006,{color:0x79796e})
  }
  b.rig='fixed'
  const latchY=h-th-.02
  for (const s of signs) b.box('latch.saddle.'+s,'steel',[s*.072,latchY+.011,0],[.026,.018,.028],
    {color:0x75746c,radius:.003,wear:.47})
  b.rod('latch','steel',[-.075,latchY,0],[.075,latchY,0],.006,{color:0x81796a,wear:.53})
}

export function stool(b,plan) {
  const m=plan.measures,top=m.seatHeight,r=m.seatRadius,foot=m.footRadius,wood=0xa77848
  b.rig='fixed'
  // The broad face gets planar world-length UVs so the cut wood grain runs
  // across the round seat instead of radiating from the lathe axis.
  b.plate('seat.dish','wood',circle(r,b.detail(48,28,12)),m.seatThickness,
    {at:[0,top-m.seatThickness*.5,0],rot:[Math.PI/2,0,0],color:wood,bevel:.0025,wear:.4,dirt:.07})
  b.ring('seat.edge','wood',[0,top-m.seatThickness*.5,0],r-.002,.0028,{color:0x936b42,n:b.detail(48,24,12)})
  for (let i=0;i<3;i++) {
    const a=i*tau/3,dx=Math.cos(a),dz=Math.sin(a)
    const lower=[dx*foot,.022,dz*foot]
    const upper=[dx*(r+.032),top-m.seatThickness-.005,dz*(r+.032)]
    b.rod('leg.'+i,'wood',lower,upper,m.legRadius,{end:m.legRadius*.82,color:wood,radius:.002,wear:.38,dirt:.09})
    b.ball('foot.'+i,'wood',[dx*foot,.011,dz*foot],[.019,.011,.019],{color:0x8f6843,n:10})
    // Broad triangular blocks transfer the seat load into the splayed legs.
    const braceA=[dx*r*.55,top-m.seatThickness-.018,dz*r*.55]
    const braceB=[dx*(r+.023),top-.052,dz*(r+.023)]
    b.rod('seat.brace.'+i,'wood',braceA,braceB,.012,{end:.009,color:0x9e713f})
  }
  // The lower trestle has three radial shelves. At the stack anchor, the next
  // stool's feet rotate 60° into the gaps between legs and rest on these lugs.
  const supportY=m.stackPitch-.009
  const legRadius=foot+(r+.032-foot)*(supportY/(top-m.seatThickness))
  const rail=[]
  for (let i=0;i<6;i++) {
    const a=i*Math.PI/3,rr=i%2===0?legRadius:foot-.002
    rail.push([rr*Math.cos(a),supportY,rr*Math.sin(a)])
  }
  b.rig='fixed'
  b.tube('stack.footrail','wood',rail,.0068,{closed:true,color:0x9d713f,steps:48,sides:7,wear:.36})
  for (let i=0;i<3;i++) {
    const a=i*tau/3+Math.PI/3
    b.rig='stackArm.'+i
    b.ball('stack.pad.'+i,'wood',[foot-.003,m.stackPitch-.002,0],[.011,.004,.011],{color:0xa07845,n:10})
  }
  b.rig='fixed'
}

export function fruitCrate(b,plan) {
  const m=plan.measures,wood=0xa87949,stain=0x765437,iron=0x514b42
  const wallTop=m.stackPitch-.012,wallHeight=wallTop-.02
  b.rig='fixed'
  for (let i=0;i<5;i++) {
    const z=(i-2)*.071
    b.box('floor.'+i,'wood',[0,.023,z],[m.length-.05,.018,.067],{color:i%2?wood:0x9b7045,radius:.0015,wear:.36,dirt:.11})
  }
  for (const s of signs) {
    b.box('runner.'+s,'wood',[s*.222,.012,0],[.038,.024,m.width-.025],{color:stain,radius:.003})
    for (const f of signs) {
      const x=s*(m.length*.5-.022),z=f*(m.width*.5-.022)
      b.box('corner.'+s+'.'+f,'wood',[x,wallHeight*.5+.02,z],[.036,wallHeight,.036],{color:stain,radius:.002})
      b.box('stack.register.'+s+'.'+f,'wood',[x,m.stackPitch-.006,z],[.042,.012,.042],{color:stain,radius:.002})
    }
    for (let j=0;j<3;j++) {
      const y=.047+j*.045
      b.box('side.'+s+'.'+j,'wood',[0,y,s*(m.width*.5-.011)],[m.length-.041,.034,.018],
        {color:j===1&&s>0?0xae8150:wood,radius:.002,wear:.34+j*.07,dirt:.1})
      if (j<2) b.box('end.'+s+'.'+j,'wood',[s*(m.length*.5-.011),y,0],[.018,.034,m.width-.04],{color:wood,radius:.002})
    }
    b.box('top.rail.'+s,'wood',[0,wallTop-.004,s*(m.width*.5-.012)],[m.length-.04,.022,.021],{color:stain,radius:.002})
  }
  // The short ends are real pierced handle boards, not a solid crate shell.
  for (const s of signs) {
    b.plate('handhold.'+s,'wood',[[-.177,-.065],[.177,-.065],[.177,.065],[-.177,.065]],.018,
      {holes:[slot(m.gripWidth,.032,0,.014,b.detail(12,8,5))],at:[s*(m.length*.5-.011),.085,0],
        rot:[0,s*Math.PI/2,0],color:wood,bevel:.0016,wear:.39})
    for (const z of [-.132,.132]) for (const y of [.044,.089,.134]) {
      b.ball('nail.'+s+'.'+z+'.'+y,'steel',[s*(m.length*.5-.0025),y,z],.0025,{color:iron,n:8})
    }
  }
  // Register rails let the next 60 x 40 cm crate bear on wood, not the fruit.
  b.box('stack.rail.left','wood',[-.272,m.stackPitch-.006,0],[.035,.012,m.width-.035],{color:stain,radius:.002})
  b.box('stack.rail.right','wood',[.272,m.stackPitch-.006,0],[.035,.012,m.width-.035],{color:stain,radius:.002})

  // Four bearing slats sit below the second layer; the first rests directly on
  // the crate floor. The close 5 × 4 pack fills the 60 × 40 cm footprint.
  if (!b.far) for (let row=0;row<m.grid[1];row++) {
    const z=(row-(m.grid[1]-1)*.5)*m.pitch[1]
    b.box('fruit.layer.support.'+row,'wood',[0,.101,z],[m.length-.058,.008,.014],
      {color:0xa87a45,radius:.0015,wear:.39})
  }
  const perLayer=m.grid[0]*m.grid[1]
  for (let i=0;i<m.capacity;i++) {
    if (b.far&&i>=perLayer) continue
    const layer=Math.floor(i/perLayer),within=i%perLayer
    const row=Math.floor(within/m.grid[0]),col=within%m.grid[0]
    const x=(col-(m.grid[0]-1)*.5)*m.pitch[0]+(layer?(row%2?.012:-.012):0)
    const z=(row-(m.grid[1]-1)*.5)*m.pitch[1]
    const variation=sample(plan.seed,'fruit',i),radius=.031+variation*.003
    const pear=i%9===1||i%11===5
    makeFruit(b,'fruit.'+i,[x,layer?.132:.064,z],radius,`${plan.seed}:${i}`,pear)
  }
}
