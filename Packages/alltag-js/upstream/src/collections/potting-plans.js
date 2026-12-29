import { X, Y, Z, O, add, sub, mul, unit, hinge } from '../math.js'

// Potting bench and nursery parts, Southern Palatinate around 1980. Clay,
// zinc, beech, bamboo and pressed peat fibre. Width X, height Y, depth Z,
// all resting on y = 0 with the user or the working side towards +Z.
export const specs={
  terracottaPot:{family:'garden',size:[.194,.165,.194],
    measures:{height:.165,rim:.0958,base:.062,wall:.009,drain:.008,floor:.0105,stackPitch:.055,capacity:2.1}},
  seedPan:{family:'garden',size:[.264,.073,.264],
    measures:{radius:.132,height:.073,floor:.016,foot:.006,drain:.0065,holeRadius:.062}},
  strawberryPot:{family:'garden',size:[.272,.34,.292],
    measures:{height:.34,neck:.086,belly:.118,wall:.011,drain:.012,pocket:.032,rows:[.1,.18,.26]}},
  orchidPot:{family:'garden',size:[.172,.132,.172],
    measures:{height:.132,base:.062,top:.078,rim:.086,wall:.007,foot:.008,drain:.012}},
  hangingBowl:{family:'garden',size:[.311,.157,.314],
    measures:{radius:.152,rimY:.15,baseRadius:.05,wire:.0026,ring:.02}},
  windowBox:{family:'garden',size:[.821,.283,.255],state:{liner:0},
    measures:{length:.8,depth:.19,height:.172,board:.018,lift:.22,bracketX:.25,hook:[.2775,-.1275],railing:.05}},
  plantSaucer:{family:'garden',size:[.23,.032,.23],
    measures:{radius:.115,height:.032,floor:.009,seat:.068,stackPitch:.011}},
  pressedFibrePot:{family:'garden',size:[.095,.1,.097],
    measures:{height:.085,top:.09,bottom:.064,wall:.0028,stackPitch:.018}},
  pottingTray:{family:'garden',size:[.76,.3,.562],
    measures:{width:.76,depth:.56,back:.3,front:.12,floor:.0412,board:.018}},
  gardenCloche:{family:'garden',size:[.316,.305,.316],state:{lift:0},
    measures:{radius:.158,height:.304,travel:.26,knob:.284}},
  caneTeepee:{family:'garden',size:[.34,.889,.325],
    measures:{height:.888,baseRadius:.1706,gorge:.8,gorgeRadius:.0145,caneRadius:[.0068,.0049],ringY:.32,canes:5}},
  seedSower:{family:'garden',size:[.428,.847,1.088],state:{turn:0,lid:0},
    measures:{wheelRadius:.14,axle:[0,.14,-.4],grip:[.19,.8,.5],beam:[.076,.23,-.09],roller:[0,.27,-.12],
      pulleys:[.052,.025],pulleyX:.042,hinge:[0,.447,-.188],lidOpen:1.95,stand:[.15,0,.27],outlet:[0,.012,-.12]}},
  transplantBoard:{family:'garden',size:[.362,.13,.242],
    measures:{length:.36,width:.24,board:.02,peg:.03,pitch:.05,grid:[6,4]}},
  rootTrainer:{family:'garden',size:[.23,.17,.2],state:{open:0},
    measures:{cells:[4,4],pitch:[.042,.044],cell:[.04,.125,.038],base:.04,hinge:[0,.0425,.0865],openAngle:1.45}},
}

// Shape formulas shared by the emitter and the survey, so data cannot drift.
const tau=Math.PI*2
export const around=(r,phi,y)=>[r*Math.sin(phi),y,r*Math.cos(phi)]
export const jarRadius=(m,y)=>m.neck+(m.belly-m.neck)*Math.sin(Math.PI*Math.min(1,Math.max(0,(y-.02)/.29)))
// Three tiers of three pockets, the middle tier turned by 60°.
export const jarPockets=m=>m.rows.flatMap((yc,row)=>[0,1,2].map(i=>({phi:(row%2?Math.PI/3:0)+i*tau/3,yc})))
export const panDrains=m=>[[0,0],...[0,1,2,3].map(i=>{
  const a=Math.PI/4+i*Math.PI/2
  return [m.holeRadius*Math.sin(a),-m.holeRadius*Math.cos(a)]
})]
// Canes are rotated copies of one line, a single ruling of a hyperboloid,
// so they pass the lashing as a twisted bundle and never cut each other.
export function teepeeCanes(m) {
  const c=m.gorge/Math.hypot(m.gorge,Math.sqrt(m.baseRadius**2-m.gorgeRadius**2)),s=Math.sqrt(1-c*c)
  const g0=[m.gorgeRadius,m.gorge,0],u0=[0,c,s],b0=add(g0,mul(u0,-m.gorge/c))
  const offset=Math.atan2(b0[0],b0[2])
  return Array.from({length:m.canes},(_,k)=>{
    const a=k*tau/m.canes-offset,ca=Math.cos(a),sa=Math.sin(a)
    const turn=v=>[v[0]*ca+v[2]*sa,v[1],-v[0]*sa+v[2]*ca]
    const gorge=turn(g0),dir=turn(u0)
    const at=l=>add(gorge,mul(dir,l))
    const lb=(m.caneRadius[0]*s-m.gorge)/c,lt=(m.height-m.caneRadius[1]*s-m.gorge)/c
    const base=at(lb)
    return {gorge,dir,at,lb,lt,base,phi:Math.atan2(base[0],base[2]),
      radius:l=>m.caneRadius[0]+(m.caneRadius[1]-m.caneRadius[0])*(l-lb)/(lt-lb)}
  })
}
export function sowerFrame(m) {
  const dir=unit(sub(m.grip,m.beam)),grips=[-1,1].map(s=>[s*m.grip[0],m.grip[1],m.grip[2]])
  const beams=[-1,1].map(s=>[s*m.beam[0],m.beam[1],m.beam[2]])
  const dirs=[-1,1].map(s=>[s*dir[0],dir[1],dir[2]])
  const on=(side,z)=>{const i=side<0?0:1,t=(z-m.beam[2])/dir[2];return add(beams[i],mul(dirs[i],t))}
  return {dir,dirs,grips,beams,on}
}
// The bowl cage is a sphere through the rim and the foot ring. The moss liner
// sits inside it on the crossed floor wires.
export function bowlShape(m) {
  const {radius:R,rimY:yr,wire:w,baseRadius:rb}=m
  const yc=((R*R+yr*yr)-(rb*rb+w*w))/(2*(yr-w)),cage=Math.hypot(R,yr-yc)
  const outer=cage-w-.0008,inner=outer-.018,bottom=5.4*w+.0003,floor=bottom+.016
  return {yc,cage,outer,inner,bottom,floor,floorRadius:Math.sqrt(inner**2-(yc-floor)**2)}
}
// Three chains laid into the bowl as a three-start coil, each falling from
// its rim hook and spiralling down the moss onto the floor to the ring.
export function bowlChains(m) {
  const g=bowlShape(m),lie=g.inner-.0022,fy=g.floor+.0022
  return [0,1,2].map(k=>{
    const phi=k*tau/3,path=[around(m.radius-.039,phi,m.rimY-.036)]
    for (let i=0;i<=48;i++) {
      const s=i/48,r=.11+(m.ring+.014-.11)*s
      path.push(around(r,phi+s*.8*tau,Math.max(fy,g.yc-Math.sqrt(lie*lie-r*r))))
    }
    let length=0
    for (let i=1;i<path.length;i++) length+=Math.hypot(...sub(path[i],path[i-1]))
    return {phi,path,length}
  })
}
// Liner drain bores sit over the gaps between the bottom boards.
export const boxDrains=[[-.3,-.0327],[-.15,.0327],[0,-.0327],[.15,.0327],[.3,-.0327]]
export const bookZ=(m,k)=>m.hinge[2]-.0205-k*m.pitch[1]
export const cellX=(m,i)=>(i-(m.cells[0]-1)/2)*m.pitch[0]
export const pegAt=(m,i,j)=>[(i-(m.grid[0]-1)/2)*m.pitch,(j-(m.grid[1]-1)/2)*m.pitch]

const both=[-1,1],down=[0,-1,0]
function ring(contact,r,n,y=0,rig='fixed',radius=.008,active=true,start=0) {
  for (let i=0;i<n;i++) contact('foot.'+i,around(r,start+i*tau/n,y),rig,radius,active)
}

const poses={
  terracottaPot(m,s,{result,anchor,contact,box,surface,access}) {
    ring(contact,.0545,3)
    anchor('rim','hand',[0,m.height,m.rim-.006],'fixed',Z)
    anchor('fill','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('drain','outlet',[0,.004,0],'fixed',down,Z)
    anchor('stack','stack',[0,m.stackPitch,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[.07,.07])
    box('pot',[0,m.height/2,0],[2*m.rim+.002,m.height,2*m.rim+.002])
    access(.3,.3)
    result.capacity=m.capacity
  },
  seedPan(m,s,{anchor,contact,box,surface,access}) {
    for (let i=0;i<4;i++) contact('foot.'+i,around(.1015,i*Math.PI/2,0),'fixed',.008)
    for (const k of both) anchor('side.'+k,'hand',[k*(m.radius-.004),m.height-.008,0],'fixed',[k,0,0])
    anchor('fill','fill',[0,m.height,0],'fixed',Y,Z)
    panDrains(m).forEach(([x,z],i)=>anchor('drain.'+i,'outlet',[x,m.foot,z],'fixed',down,Z))
    surface('floor',[0,m.floor,0],[.19,.19])
    box('pan',[0,m.height/2,0],[2*m.radius,m.height,2*m.radius])
    access(.32,.4)
  },
  strawberryPot(m,s,{anchor,contact,box,access}) {
    ring(contact,.072,3)
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('rim','hand',[0,m.height-.01,.097],'fixed',Z)
    anchor('drain','outlet',[0,.004,0],'fixed',down,Z)
    jarPockets(m).forEach(({phi,yc},i)=>{
      const ye=yc-.02
      anchor('pocket.'+i,'cargo',around(jarRadius(m,ye)+m.pocket*.45,phi,ye+.004),'fixed',[Math.sin(phi),0,Math.cos(phi)],Y)
    })
    box('jar',[0,m.height/2,-.005],[.272,m.height,.292])
    access(.34,.4)
  },
  orchidPot(m,s,{anchor,contact,box,access}) {
    ring(contact,.05,3,0,'fixed',.009)
    anchor('rim','hand',[0,m.height,m.rim-.005],'fixed',Z)
    anchor('fill','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('drain','outlet',[0,m.foot,0],'fixed',down,Z)
    box('pot',[0,m.height/2,0],[2*m.rim,m.height,2*m.rim])
    access(.3,.3)
  },
  hangingBowl(m,s,{result,anchor,contact,box,surface,access,spaces}) {
    for (let i=0;i<4;i++) contact('ring.'+i,around(m.baseRadius,Math.PI/4+i*Math.PI/2,0),'fixed',.005)
    // Hung, each chain runs from its rim hook to the ring above the centre.
    const length=Math.min(...bowlChains(m).map(c=>c.length))+.012,drop=Math.sqrt(length**2-m.radius**2)
    for (let k=0;k<3;k++) anchor('clip.'+k,'mount',around(m.radius,k*tau/3,m.rimY+.004),'fixed',Y,[Math.sin(k*tau/3),0,Math.cos(k*tau/3)])
    anchor('ring','hand',[0,.031,0],'fixed',Y,Z)
    anchor('hang','suspend',[0,m.rimY+drop,0],'fixed',Y,Z)
    anchor('fill','fill',[0,m.rimY,0],'fixed',Y,Z)
    surface('liner',[0,.027,0],[.05,.05])
    box('bowl',[0,.0785,.0015],[.311,.157,.314])
    // Chains, ring and hook rise this far above the rim once the bowl is hung.
    box('chains',[0,m.rimY+drop/2,0],[2*m.radius,drop,2*m.radius],'fixed',spaces)
    access(.3,.36)
    result.chainLength=length
    result.hangHeight=m.rimY+drop
  },
  windowBox(m,s,{result,rigs,anchor,contact,four,box,surface,access,spaces}) {
    const lift=s.liner*m.lift
    rigs.liner=hinge(Y,0,O,[0,lift,0])
    four(.3,.08)
    for (const k of both) {
      anchor('hook.'+k,'mount',[k*m.bracketX,m.hook[0],m.hook[1]],'fixed',Y,[0,0,-1])
      anchor('grip.'+k,'hand',[k*.397,.177,0],'liner',[k,0,0],Y)
      box('bracket.'+k,[k*m.bracketX,.17,-.1285],[.026,.226,.063])
    }
    anchor('fill','fill',[0,m.height,0],'liner',Y,Z)
    for (const [i,[x,z]] of boxDrains.entries()) anchor('drain.'+i,'outlet',[x,.0389,z],'liner',down,Z)
    surface('liner',[0,.0405,0],[.74,.13],'liner')
    box('box',[0,.0865,0],[m.length,.173,m.depth])
    box('liner',[0,.1085,0],[.822,.142,.168],'liner')
    box('lift',[0,.29,0],[.822,.24,.16],'fixed',spaces)
    access(.5,.9)
    result.linerHeight=lift
  },
  plantSaucer(m,s,{anchor,contact,box,surface,access}) {
    ring(contact,.092,3)
    anchor('pot','cargo',[0,m.floor,0],'fixed',Y,Z)
    anchor('rim','hand',[0,m.height,m.radius-.003],'fixed',Z)
    anchor('stack','stack',[0,m.stackPitch,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[.13,.13])
    box('saucer',[0,m.height/2,0],[2*m.radius,m.height,2*m.radius])
    access(.3,.3)
  },
  pressedFibrePot(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) contact('corner.'+i,around(.0395,Math.PI/4+i*Math.PI/2,0),'fixed',.004)
    anchor('rim','hand',[0,m.height,m.top/2],'fixed',Z)
    anchor('fill','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('drain','outlet',[0,.003,0],'fixed',down,Z)
    anchor('stack','stack',[0,m.stackPitch,0],'fixed',Y,Z)
    box('pot',[0,m.height/2,0],[.095,m.height,.095])
    box('label',[0,.0925,-.046],[.014,.015,.008])
    access(.25,.3)
  },
  pottingTray(m,s,{anchor,contact,four,box,surface,access}) {
    four(.3,.25)
    for (const k of both) {
      anchor('carry.'+k,'hand',[k*(m.width/2-m.board/2),.235,-.17],'fixed',[k,0,0],Y)
      box('side.'+k,[k*(m.width/2-m.board/2),m.back/2,0],[m.board,m.back,m.depth+.002])
    }
    anchor('work','operate',[0,m.floor,.15],'fixed',Y,Z)
    anchor('soil','cargo',[.06,.146,-.09],'fixed',Y,Z)
    surface('floor',[0,m.floor,.008],[.7,.5])
    box('back',[0,m.back/2,-.271],[m.width,m.back,m.board])
    box('floor',[0,m.floor/2,0],[m.width,m.floor,m.depth+.002])
    box('heap',[.06,.093,-.09],[.432,.106,.326])
    box('dibber',[.228,.056,.205],[.212,.034,.092])
    access(.6,.8)
  },
  gardenCloche(m,s,{result,rigs,anchor,contact,box,access,spaces}) {
    const rise=s.lift*m.travel
    rigs.bell=hinge(Y,0,O,[0,rise,0])
    ring(contact,.152,3,0,'bell',.006,s.lift===0)
    anchor('knob','hand',[0,m.knob,0],'bell',Y,Z)
    box('bell',[0,m.height/2,0],[2*m.radius,m.height+.002,2*m.radius],'bell')
    box('bed',[0,.115,0],[.28,.23,.28],'fixed',spaces)
    access(.4,.45)
    result.clearance=rise
  },
  caneTeepee(m,s,{anchor,contact,box,access,spaces}) {
    for (const [k,cane] of teepeeCanes(m).entries()) {
      contact('tip.'+k,[cane.base[0],0,cane.base[2]],'fixed',.007)
      anchor('tip.'+k,'socket',[cane.base[0],0,cane.base[2]],'fixed',mul(cane.dir,-1),[Math.sin(cane.phi),0,Math.cos(cane.phi)])
      const l=(.55-m.gorge)/cane.dir[1],p=cane.at(l)
      anchor('tie.'+k,'mount',p,'fixed',unit([p[0],0,p[2]]),Y)
    }
    anchor('lash','hand',[0,m.gorge,0],'fixed',Y,Z)
    box('lower',[0,.2,.016],[.344,.4,.328])
    box('upper',[0,.645,0],[.2,.49,.2])
    box('climb',[0,.45,0],[.5,.9,.5],'fixed',spaces)
    access(.4,.5)
  },
  seedSower(m,s,{result,rigs,anchor,contact,box,access,spaces}) {
    const a=-s.turn*tau,ratio=m.pulleys[0]/m.pulleys[1],f=sowerFrame(m)
    rigs.wheel=hinge(X,a,m.axle,m.axle)
    rigs.roller=hinge(X,a*ratio,m.roller,m.roller)
    rigs.lid=hinge(X,-s.lid*m.lidOpen,m.hinge,m.hinge)
    contact('tyre',[0,0,m.axle[2]],'fixed',.02)
    // Drag chain on the ground where its laid path crosses z = 0.02.
    contact('chain',[.0074,0,.02],'fixed',.01)
    for (const [i,k] of both.entries()) {
      contact('stand.'+k,[k*m.stand[0],0,m.stand[2]],'fixed',.015)
      anchor('grip.'+k,'hand',f.grips[i],'fixed',mul(f.dirs[i],-1),Y)
      box('beam.'+k,[k*.136,.5285,.224],[.16,.64,.65])
      box('stand.'+k,[k*.145,.245,.225],[.05,.49,.15])
    }
    anchor('axle','joint',m.axle,'fixed',X)
    anchor('roller','joint',m.roller,'roller',X)
    anchor('hopper','fill',[0,.44,-.12],'fixed',Y,Z)
    anchor('outlet','outlet',m.outlet,'fixed',down,Z)
    anchor('lid','hand',[0,.449,-.046],'lid',Y,Z)
    box('wheel',[0,m.axle[1],m.axle[2]],[.1,2*m.wheelRadius+.002,2*m.wheelRadius+.002],'wheel')
    box('drive',[0,.1925,-.265],[.146,.215,.39])
    box('hopper',[0,.367,-.122],[.158,.156,.142])
    box('coulter',[0,.12,-.14],[.02,.24,.1])
    box('chain',[0,.016,.007],[.04,.032,.2])
    box('crossbar',[0,.7227,.42],[.35,.026,.026])
    box('lid',[0,.442,-.112],[.165,.016,.156],'lid')
    box('operator',[0,.55,.85],[.7,1.1,.6],'fixed',spaces)
    box('row',[0,.1,-.9],[.25,.2,.6],'fixed',spaces)
    access(.6,.6)
    result.wheelAngle=a
    result.rollerAngle=a*ratio
    result.travel=s.turn*tau*m.wheelRadius
  },
  transplantBoard(m,s,{anchor,contact,box,access}) {
    const [nx,nz]=m.grid,hx=(nx-1)/2*m.pitch,hz=(nz-1)/2*m.pitch
    for (const i of both) for (const j of both) contact('peg.'+i+'.'+j,[i*hx,0,j*hz],'fixed',.003)
    anchor('grip','hand',[0,.115,0],'fixed',X,Y)
    anchor('hang','mount',[m.length/2-.022,m.peg+m.board,0],'fixed',Y,Z)
    for (let i=0;i<nx;i++) for (let j=0;j<nz;j++) {
      const [x,z]=pegAt(m,i,j)
      anchor('hole.'+i+'.'+j,'cargo',[x,0,z],'fixed',Y,Z)
    }
    box('board',[0,m.peg+m.board/2,0],[m.length+.002,m.board,m.width+.002])
    box('pegs',[0,m.peg/2,0],[2*hx+.014,m.peg,2*hz+.014])
    box('handle',[0,.09,0],[.182,.08,.03])
    access(.35,.4)
  },
  rootTrainer(m,s,{result,rigs,anchor,contact,four,box,access,spaces}) {
    const angle=s.open*m.openAngle
    rigs.leaf=hinge(X,angle,m.hinge,m.hinge)
    four(.103,.085)
    const top=m.base+m.cell[1]
    anchor('leaf','hand',[0,top+.003,m.hinge[2]+.002],'leaf',Z,Y)
    for (const k of both) anchor('carry.'+k,'hand',[k*.103,.14,0],'fixed',[k,0,0],Y)
    for (let k=0;k<m.cells[1];k++) for (let i=0;i<m.cells[0];i++) {
      anchor('cell.'+k+'.'+i,'cargo',[cellX(m,i),.1495,bookZ(m,k)],'fixed',Y,Z)
    }
    box('rack',[0,.085,0],[.23,.17,.2])
    box('leaf',[0,(m.base+top)/2+.002,m.hinge[2]+.002],[.172,m.cell[1]+.012,.008],'leaf')
    box('swing',[0,.07,.165],[.18,.14,.13],'fixed',spaces)
    access(.35,.4)
    result.leafAngle=angle
  },
}

export function pose(plan,state,api) {
  const make=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!make) throw new RangeError('Unknown potting object '+plan.kind)
  make(plan.measures,state,api)
  return api.result
}
