import { X, Y, Z, O, hinge, sample } from '../math.js'

// Packed goods and remnants of work around a Palatinate wine village, 1975–1985.
// Width across X, height along Y, depth along Z, metres. +Z faces the operator.
const tau=Math.PI*2,signs=[-1,1],root3=Math.sqrt(3)/2

// Sizes are the surveyed extents of the built models at rest, to the millimetre
// where the form is fixed and to the nearest half centimetre where the seed moves it.
export const specs = {
  potatoSack: {family:'market',size:[.475,.535,.385],
    measures:{capacity:25,base:[.15,.12],belly:[.215,.18],mouth:[.165,.135],rimY:.52,fillY:.445,cuff:.016}},
  coalSack: {family:'market',size:[.42,.62,.355],
    measures:{capacity:25,body:[.4,.24],height:.62,fillY:.46,tearDepth:.27,spillZ:.19}},
  refuseSack: {family:'market',size:[.517,.548,.475],
    measures:{capacity:70,radius:.255,shoulderY:.36,tieY:.47,topY:.548}},
  flourSack: {family:'market',size:[.144,.205,.098],
    measures:{mass:2.5,body:[.14,.09],shoulderY:.172,topY:.205}},
  splitLogs: {family:'market',size:[.29,.4,.29],
    measures:{radius:.145,length:.33,ringY:[.085,.245],handleY:.4}},
  boxStrap: {family:'market',size:[.342,.068,.404],
    measures:{inner:.1,outer:.17,width:.016,rise:.05,tail:.06,sweep:1.75}},
  strawBale: {family:'market',size:[.872,.366,.473],
    measures:{length:.86,height:.36,width:.46,strings:.115,bite:.016,flakes:9,stackPitch:.36,mass:14}},
  sackScale: {family:'market',size:[.857,1.518,.75],state:{load:0},
    measures:{capacity:50,travel:.06,apex:[0,1.5,0],footRadius:.46,headRadius:.062,
      bodyTop:1.34,bodyBottom:1.04,pointerY:1.3,hook:[0,.893,0]}},
  seedPacket: {family:'market',size:[.08,.02,.172],
    measures:{packet:[.08,.115],offsetZ:.02,bulge:.006,flap:.02}},
  burlapRoll: {family:'market',size:[.94,.198,.47],
    measures:{width:.9,radius:.1,core:.028,axisZ:-.12,tail:.36}},
  paperBag: {family:'market',size:[.223,.303,.145],
    measures:{capacity:6,body:[.22,.12],height:.3,gusset:.028}},
  twineSpool: {family:'market',size:[.171,.207,.246],state:{turn:0},
    measures:{baseRadius:.08,spoolRadius:.055,spool:[.036,.166],eye:[-.082,.13,0],turns:3,tail:[.02,.0045,.16]}},
  butterPaperRoll: {family:'market',size:[.436,.168,.237],state:{turn:0,lift:0},
    measures:{base:[.42,.2],axle:[0,.113,0],radius:.055,width:.3,hinge:[0,.059,.045],blade:[0,.047,.095],liftAngle:.95}},
  eggCarton: {family:'market',size:[.25,.138,.181],state:{lid:.7},
    measures:{grid:[5,2],pitch:.048,length:.25,depth:.106,hingeY:.035,lidHeight:.034,openAngle:2.9}}
}

/** Radial directions of the tripod feet: back, front left, front right. */
export const tripod=[[0,-1],[-root3,.5],[root3,.5]]
/** The one cup a seed leaves empty so the moulded cavity stays visible. */
export const emptyCell=plan=>Math.floor(sample(plan.seed,'egg-gap')*plan.measures.grid[0]*plan.measures.grid[1])

// Appends transforms, contacts, anchors and clearances. Every moving frame
// here is the frame its meshes are emitted in.
export function pose(plan,state,{result,rigs,anchor,contact,four,box,surface,access,spaces}) {
  const {kind,measures:m,size}=plan

  if (kind==='potatoSack') {
    four(m.base[0]*.7,m.base[1]*.7)
    box('body',[0,m.rimY*.5,0],[m.belly[0]*2+.02,m.rimY,m.belly[1]*2+.02])
    for (const s of signs) anchor('rim.'+s,'hand',[s*(m.mouth[0]+m.cuff),m.rimY-m.cuff,0],'fixed',[s,0,0],Y)
    anchor('mouth','fill',[0,m.rimY,0],'fixed',Y,Z)
    anchor('load','cargo',[0,m.fillY,0],'fixed',Y,Z)
    access(.45,.56)
  } else if (kind==='coalSack') {
    const hx=m.body[0]*.5,hz=m.body[1]*.5
    four(hx*.72,hz*.68)
    contact('spill',[0,0,m.spillZ],'fixed',.03)
    box('body',[0,m.height*.5,0],[m.body[0]+.02,m.height,m.body[1]+.02])
    box('spill',[0,.035,(hz+m.spillZ+.04)*.5],[.22,.07,m.spillZ+.04-hz])
    for (const s of signs) anchor('corner.'+s,'hand',[s*hx*.9,m.height-.03,-hz*.6],'fixed',[s,0,0],Y)
    anchor('load','cargo',[0,m.fillY,0],'fixed',Y,Z)
    anchor('tear','fill',[0,m.height-m.tearDepth,hz],'fixed',Z,Y)
    access(.5,.56)
  } else if (kind==='refuseSack') {
    four(.11,.1)
    box('body',[0,m.shoulderY*.5+.03,0],[m.radius*2+.02,m.shoulderY+.06,m.radius*1.86+.02])
    box('neck',[0,(m.shoulderY+.06+m.topY)*.5,0],[.2,m.topY-m.shoulderY-.06,.2])
    anchor('neck','hand',[0,m.tieY+.014,0],'fixed',Y,Z)
    anchor('tuft','hand',[0,m.topY-.012,0],'fixed',X,Y)
    access(.45,.58)
  } else if (kind==='flourSack') {
    const hx=m.body[0]*.5,hz=m.body[1]*.5
    four(hx*.86,hz*.8,'fixed',0)
    box('pack',[0,m.topY*.5,0],[m.body[0]+.006,m.topY,m.body[1]+.008])
    anchor('grip','hand',[0,m.shoulderY*.6,hz],'fixed',Z,Y)
    anchor('roll','hand',[0,m.topY,0],'fixed',X,Y)
    surface('top',[0,m.topY,0],[m.body[0]*.9,m.body[1]*.36])
    access(.3,.3)
  } else if (kind==='splitLogs') {
    for (let i=0;i<3;i++) {
      const a=tau*(i+.25)/3
      contact('end.'+i,[m.radius*.62*Math.cos(a),0,m.radius*.62*Math.sin(a)],'fixed',.03)
    }
    box('bundle',[0,m.length*.5+.005,0],[m.radius*2+.01,m.length+.01,m.radius*2+.01])
    box('handle',[0,(m.length+m.handleY)*.5,0],[.02,m.handleY-m.length,m.radius*1.7])
    anchor('handle','hand',[0,m.handleY-.006,0],'fixed',X,Y)
    for (const [i,y] of m.ringY.entries()) anchor('ring.'+i,'joint',[0,y,0],'fixed',Y,Z)
    surface('ends',[0,m.length*.94,0],[m.radius*1.2,m.radius*1.2])
    access(.42,.5)
  } else if (kind==='boxStrap') {
    const mid=(m.inner+m.outer)*.5
    for (let i=0;i<4;i++) contact('coil.'+i,[mid*Math.cos(tau*i/4+.6),0,mid*Math.sin(tau*i/4+.6)],'fixed',.02)
    for (const s of signs) contact('tie.'+s,[0,0,s*mid],'fixed',.008)
    box('coil',[0,(m.width+m.rise)*.5,0],[m.outer*2,m.width+m.rise+.003,m.outer*2])
    box('tail',[m.outer*.42,m.width*.5,m.outer+m.tail*.48],[m.outer*1.5,m.width+.002,m.tail+.012])
    anchor('eye','hand',[0,m.width+m.rise*.5,0],'fixed',Y,Z)
    // The cut end points along the band, away from the coil.
    const tip=[(m.outer+m.tail)*Math.cos(m.sweep),m.width*.5,(m.outer+m.tail)*Math.sin(m.sweep)]
    anchor('tail','hand',tip,'fixed',[-Math.sin(m.sweep),0,Math.cos(m.sweep)],Y)
    access(.4,.46)
  } else if (kind==='strawBale') {
    four(m.length*.42,m.width*.3)
    box('bale',[0,m.height*.5,0],[m.length+.012,m.height,m.width])
    surface('top',[0,m.height,0],[m.length-.08,m.width-.1])
    // The hand closes round each string where it lies in its groove on top.
    for (const s of signs) anchor('string.'+s,'hand',[0,m.height-m.bite+.003,s*m.strings],'fixed',X,Y)
    anchor('stack','stack',[0,m.stackPitch,0])
    access(.6,.9)
  } else if (kind==='sackScale') {
    const drop=state.load*m.travel,headY=m.apex[1]-.02
    rigs.draw=hinge(Y,0,O,[0,0-drop,0])
    tripod.forEach(([dx,dz],i)=>{
      const foot=[dx*m.footRadius,0,dz*m.footRadius]
      const run=m.footRadius-m.headRadius,len=Math.hypot(run,headY)
      // A static frame along each pole gives the placement an oriented leg box.
      rigs['leg.'+i]=hinge([-dz,0,dx],Math.atan2(run,headY),foot,foot)
      contact('foot.'+i,foot,'fixed',.03)
      box('leg.'+i,[foot[0],len*.5,foot[2]],[.05,len,.05],'leg.'+i)
    })
    box('head',[0,m.apex[1],0],[.15,.06,.15])
    box('balance',[0,(m.bodyTop+m.bodyBottom)*.5+.02,0],[.06,m.bodyTop-m.bodyBottom+.08,.04])
    box('hook',[0,m.hook[1]+.07,.008],[.03,.17,.07],'draw')
    anchor('hook','load',m.hook,'draw',[0,-1,0],Z)
    anchor('pointer','readout',[0,m.pointerY,.02],'draw',Z,Y)
    anchor('eye','joint',[0,m.apex[1]-.04,0],'fixed',Y,Z)
    anchor('head','hand',[0,m.apex[1]+.02,0],'fixed',Y,Z)
    box('hang',[0,m.hook[1]*.5,0],[.5,m.hook[1],.5],'fixed',spaces)
    access(.6,.8)
    result.reading=state.load*m.capacity
    result.extension=drop
  } else if (kind==='seedPacket') {
    const hx=m.packet[0]*.5,hz=m.packet[1]*.5,z=m.offsetZ
    for (const s of signs) for (const f of signs) contact('corner.'+s+'.'+f,[s*hx*.9,0,z+f*hz*.9],'fixed',.006)
    box('packet',[0,.006,z],[m.packet[0],.012,m.packet[1]])
    box('seeds',[0,.005,z-hz-.03],[m.packet[0],.01,.06])
    anchor('pinch','hand',[0,m.flap*.6,z-hz],'fixed',[0,0,-1],Y)
    anchor('seeds','cargo',[0,0,z-hz-.03],'fixed',Y,Z)
    surface('face',[0,m.bulge,z],[m.packet[0]*.7,m.packet[1]*.6])
    access(.25,.25)
  } else if (kind==='burlapRoll') {
    const hw=m.width*.5,r=m.radius,end=m.axisZ+m.tail
    for (const s of signs) {
      contact('roll.'+s,[s*hw*.8,0,m.axisZ],'fixed',.03)
      contact('tail.'+s,[s*hw*.8,0,end-.03],'fixed',.02)
      anchor('core.'+s,'hand',[s*(hw+.02),r-.004,m.axisZ],'fixed',[s,0,0],Y)
    }
    box('roll',[0,r,m.axisZ],[m.width+.04,r*2,r*2])
    box('tail',[0,.012,(m.axisZ+r+end)*.5],[m.width,.024,end-m.axisZ-r])
    anchor('edge','hand',[0,.004,end],'fixed',Z,Y)
    surface('cloth',[0,.004,(m.axisZ+r+end)*.5],[m.width*.9,(end-m.axisZ-r)*.8])
    access(.5,.94)
  } else if (kind==='paperBag') {
    const hx=m.body[0]*.5,hz=m.body[1]*.5
    four(hx*.85,hz*.8)
    box('bag',[0,m.height*.5,0],[m.body[0]+.012,m.height+.004,m.body[1]+.016])
    for (const s of signs) anchor('rim.'+s,'hand',[0,m.height,s*hz],'fixed',[0,0,s],Y)
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('load','cargo',[0,.003,0],'fixed',Y,Z)
    access(.3,.3)
  } else if (kind==='twineSpool') {
    const angle=state.turn*m.turns*tau,mid=(m.spool[0]+m.spool[1])*.5
    rigs.spool=hinge(Y,angle,O,O)
    for (let i=0;i<3;i++) {
      const a=tau*i/3+.5
      contact('base.'+i,[m.baseRadius*.8*Math.cos(a),0,m.baseRadius*.8*Math.sin(a)],'fixed',.012)
    }
    box('base',[0,.012,0],[m.baseRadius*2,.024,m.baseRadius*2])
    box('spool',[0,mid,0],[m.spoolRadius*2,m.spool[1]-m.spool[0],m.spoolRadius*2],'spool')
    box('guide',[m.eye[0],m.eye[1]*.5+.012,0],[.03,m.eye[1]+.024,.03])
    box('tail',[-.03,.006,m.tail[2]*.5+.04],[.12,.012,m.tail[2]-.06])
    anchor('spindle','joint',[0,mid,0],'spool',Y,X)
    anchor('eye','guide',m.eye,'fixed',Z,Y)
    anchor('tail','hand',m.tail,'fixed',[.93,0,.37],Y)
    anchor('spool','hand',[0,m.spool[1]+.03,0],'fixed',Y,Z)
    access(.35,.3)
    result.spoolAngle=angle
    result.payout=angle*m.spoolRadius
  } else if (kind==='butterPaperRoll') {
    const turn=state.turn*tau,raise=state.lift*m.liftAngle
    rigs.roll=hinge(X,turn,m.axle,m.axle)
    rigs.blade=hinge(X,-raise,m.hinge,m.hinge)
    four(m.base[0]*.5-.02,m.base[1]*.5-.02)
    box('base',[0,.012,0],[m.base[0],.024,m.base[1]])
    box('roll',m.axle,[m.width,m.radius*2,m.radius*2],'roll')
    for (const s of signs) box('cheek.'+s,[s*(m.base[0]*.5-.02),.024+(m.axle[1]-.014)*.5,0],[.008,m.axle[1]-.014,.14])
    box('blade',[0,m.blade[1]+.002,m.blade[2]+.006],[.37,.016,.03],'blade')
    box('web',[0,.03,m.blade[2]+.022],[m.width,.04,.044])
    anchor('axle','joint',m.axle,'roll',X,Y)
    anchor('hinge','joint',m.hinge,'fixed',X,Y)
    anchor('lift','hand',[.172,m.blade[1]+.013,m.blade[2]+.009],'blade',Y,Z)
    anchor('tear','hand',[0,.016,m.blade[2]+.04],'fixed',[0,-.5,.866],[0,.866,.5])
    anchor('edge','cut',[0,m.blade[1]-.005,m.blade[2]+.016],'blade',Z,Y)
    box('pull',[0,.1,m.blade[2]+.2],[m.width+.06,.2,.32],'fixed',spaces)
    access(.5,.5)
    result.rollAngle=turn
    result.payout=turn*m.radius
    result.bladeAngle=raise
  } else if (kind==='eggCarton') {
    const open=state.lid*m.openAngle,hz=m.depth*.5,pivot=[0,m.hingeY,-hz],[nx,nz]=m.grid
    rigs.lid=hinge(X,-open,pivot,pivot)
    for (const s of signs) for (const f of signs) contact('cup.'+s+'.'+f,[s*(nx-1)*.5*m.pitch,0,f*(nz-1)*.5*m.pitch],'fixed',.011)
    box('tray',[0,m.hingeY*.5,0],[m.length,m.hingeY,m.depth])
    box('eggs',[0,m.hingeY+.012,0],[m.length-.03,.024,m.depth-.02])
    box('lid',[0,m.hingeY+m.lidHeight*.5,0],[m.length,m.lidHeight,m.depth],'lid')
    const empty=emptyCell(plan)
    for (let k=0;k<nx*nz;k++) {
      anchor('cell.'+k,'cargo',[(k%nx-(nx-1)*.5)*m.pitch,.002,(Math.floor(k/nx)-(nz-1)*.5)*m.pitch],'fixed',Y,Z)
    }
    anchor('hinge','joint',pivot,'fixed',X,Y)
    anchor('latch','hand',[0,m.hingeY-.006,hz+.002],'lid',Z,Y)
    anchor('carry','hand',[0,m.hingeY*.5,hz],'fixed',Z,Y)
    box('swing',[0,(m.hingeY+m.depth+.02)*.5,-hz*.5-.02],[m.length+.02,m.hingeY+m.depth+.02,m.depth*1.5+m.lidHeight+.05],'fixed',spaces)
    access(.3,.3)
    result.lidAngle=open
    result.empty=empty
    result.eggs=nx*nz-1
  } else {
    throw new RangeError('Unknown packing object '+kind)
  }
  return result
}
