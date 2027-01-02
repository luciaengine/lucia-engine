import { identity, X, Y, Z, O, hinge, compose } from '../math.js'

const signs = [-1,1]

export const marketSpecs = {
  foldingTable: {family:'market',size:[1.24,.75,.72],state:{fold:0},measures:{length:1.2,width:.68,height:.74,top:.024,frameX:.43,footZ:.265,openAngle:0,closedAngle:1.24}},
  stool: {family:'market',size:[.46,.49,.46],measures:{seatHeight:.462,seatRadius:.145,footRadius:.207,seatThickness:.03,stackPitch:.224,stackYaw:Math.PI/3,legRadius:.016}},
  mug: {family:'market',size:[.182,.116,.112],measures:{radius:.047,base:.009,lip:.105,capacity:.35,handleReach:.091}},
  basket: {family:'market',size:[.43,.606,.35],measures:{bottom:[.275,.194],rim:[.354,.268],bodyHeight:.305,handleRise:.273,baseY:.015,capacity:12}},
  fruitCrate: {family:'market',size:[.60,.17,.40],measures:{length:.60,width:.40,stackPitch:.17,capacity:40,grid:[5,4],pitch:[.106,.082],gripWidth:.132}},
  sack: {family:'market',size:[.46,.57,.42],measures:{capacity:35,height:.54,width:.43,tieY:.516,baseY:.012,baseRadius:.068,shoulderY:.432}},
  scale: {family:'market',size:[.35,.56,.34],state:{load:6},measures:{capacity:15,platformY:.215,dialRadius:.086,dialCenter:[0,.429,-.126],needleLength:.065,
    panels:[{id:'weight',at:[0,.429,-.118],width:.168,height:.168,yaw:0}]}},
  handcart: {family:'market',size:[.78,.82,1.26],state:{distance:0,steer:0},measures:{bed:[.58,.31,.76],wheelRadius:.155,wheelCenterY:.159,wheelTrack:.67,wheelbase:.538,rearZ:-.235,frontZ:.303,handleY:.74,handleZ:.78,turnPivot:[0,.159,.303],capacity:45}},
  gloves: {family:'market',size:[.46,.07,.34],measures:{pairSpacing:.202,palmHeight:.025,fingerLength:.146}},
  milkCan: {family:'market',size:[.40,.65,.40],measures:{radius:.143,base:.01,lip:.594,height:.625,capacity:20,handleY:.478}},
}

// Appends the market family's transform, contact, support, and clearance plan.
// The dispatcher owns state validation and the shared result arrays.
export function marketPose(plan,state,{result,rigs,anchor,contact,four,box,surface,access,spaces}) {
  const {kind,measures:m,size}=plan
  if (!rigs.fixed) rigs.fixed=identity

  if (kind==='foldingTable') {
    const fold=state.fold, h=m.height, angle=m.openAngle+(m.closedAngle-m.openAngle)*fold
    const pivotY=h-m.top-.018
    const leftPivot=[-m.frameX,pivotY,0],rightPivot=[m.frameX,pivotY,0]
    rigs.tableLeft=hinge(Z,angle,leftPivot,leftPivot)
    rigs.tableRight=hinge(Z,-angle,rightPivot,rightPivot)
    box('top',[0,h-m.top*.5,0],[m.length,m.top,m.width])
    if (fold<.001) surface('table',[0,h,0],[m.length,m.width])
    for (const [name,rig,x,zOffset] of [['left','tableLeft',-m.frameX,-.035],['right','tableRight',m.frameX,.035]]) {
      for (const s of signs) {
        contact('foot.'+name+'.'+s,[x,0,s*m.footZ+zOffset],rig,.018,fold<.001)
        anchor('hinge.'+name+'.'+s,'joint',[x,pivotY,s*.178+zOffset],'fixed',Z)
      }
      box('frame.'+name,[x,pivotY*.5,zOffset],[.052,h*.92,2*(m.footZ+Math.abs(zOffset))+.04],rig)
    }
    anchor('carry','hand',[0,h+.025,0])
    if (fold<.999) access(.72,1.1)
    result.foldAngle=angle
  } else if (kind==='stool') {
    const top=m.seatHeight, r=m.footRadius
    for (let i=0;i<3;i++) {
      const a=i*Math.PI*2/3
      contact('foot.'+i,[Math.cos(a)*r,0,Math.sin(a)*r],'fixed',.018)
    }
    box('seat',[0,top-m.seatThickness*.5,0],[m.seatRadius*2,m.seatThickness,m.seatRadius*2])
    surface('seat',[0,top,0],[m.seatRadius*1.72,m.seatRadius*1.72])
    for (let i=0;i<3;i++) {
      const a=i*Math.PI*2/3,lo=m.stackPitch-.009
      const rr=m.footRadius+(m.seatRadius+.032-m.footRadius)*(lo/(top-m.seatThickness))
      const x=Math.cos(a)*rr,z=Math.sin(a)*rr
      box('leg.'+i,[x,top*.47,z],[.034,top*.89,.034])
      const mid=a+Math.PI/3
      rigs['stackArm.'+i]=hinge(Y,-mid,O,O)
      box('stack.pad.'+i,[m.footRadius-.003,m.stackPitch-.002,0],[.022,.008,.022],'stackArm.'+i)
    }
    box('stack.footrail',[0,m.stackPitch-.009,0],[m.footRadius*2+.014,.014,m.footRadius*2+.014])
    anchor('sit','seat',[0,top,0])
    anchor('stack','stack',[0,m.stackPitch,0])
    access(.44,.45)
  } else if (kind==='mug') {
    rigs.vessel=hinge(Y,0,O,[0,-m.base,0])
    four(m.radius*.77,m.radius*.77,'vessel',m.base)
    box('mug',[-.018,m.lip*.5,0],[size[0],m.lip,size[2]],'vessel')
    anchor('handle','hand',[-m.handleReach,.055,0], 'vessel', [-1,0,0], Y)
    anchor('mouth','fill',[0,m.lip,0],'vessel',Y)
    access(.24,.24,'vessel')
  } else if (kind==='basket') {
    rigs.basket=hinge(Y,0,O,[0,-m.baseY,0])
    four(m.bottom[0]*.49,m.bottom[1]*.49,'basket',m.baseY)
    box('body',[0,m.bodyHeight*.48,0],[m.rim[0],m.bodyHeight,m.rim[1]],'basket')
    anchor('handle','hand',[0,m.bodyHeight+m.handleRise*.92,0],'basket',X)
    anchor('rim','edge',[0,m.bodyHeight,0],'basket')
    access(.38,.42,'basket')
  } else if (kind==='fruitCrate') {
    four(.257,.158)
    surface('floor',[0,.032,0],[m.length-.045,m.width-.045])
    surface('stackRim',[0,m.stackPitch,0],[m.length,m.width])
    anchor('stack','stack',[0,m.stackPitch,0])
    anchor('handle.left','hand',[-m.length*.49,.11,0],'fixed',[-1,0,0],Y)
    anchor('handle.right','hand',[m.length*.49,.11,0],'fixed',[1,0,0],Y)
    const perLayer=m.grid[0]*m.grid[1]
    for (let i=0;i<m.capacity;i++) {
      const layer=Math.floor(i/perLayer),within=i%perLayer
      const row=Math.floor(within/m.grid[0]),col=within%m.grid[0]
      const x=(col-(m.grid[0]-1)*.5)*m.pitch[0]+(layer?(row%2?.012:-.012):0)
      const z=(row-(m.grid[1]-1)*.5)*m.pitch[1]
      anchor('fruit.'+i,'cargo',[x,layer?.132:.064,z])
    }
    box('crate',[0,size[1]*.5,0],size)
    access(.46,.58)
  } else if (kind==='sack') {
    rigs.sack=hinge(Y,0,O,[0,-m.baseY,0])
    four(.05,.045,'sack',m.baseY)
    box('body',[0,m.tieY*.5,0],[size[0]*.91,m.tieY,size[2]*.91],'sack')
    anchor('tie','hand',[0,m.tieY,0],'sack',Y,Z)
    anchor('lift','hand',[0,m.tieY-.018,0],'sack')
    access(.35,.38,'sack')
  } else if (kind==='scale') {
    for (const s of signs) for (const f of signs) contact('foot.'+s+'.'+f,[s*.114,0,f*.09-.025],'fixed',.012)
    box('base',[0,.085,-.025],[.29,.17,.27])
    box('dial',[0,m.dialCenter[1],m.dialCenter[2]-.01],[.22,.22,.035])
    surface('platform',[0,m.platformY,-.025],[.235,.22])
    box('platform',[0,m.platformY-.012,-.025],[.245,.024,.23])
    const pivot=m.dialCenter
    rigs.needle=hinge([0,0,1],-.28-(state.load/m.capacity)*4.35,pivot,pivot)
    anchor('weigh','load',[0,m.platformY+.012,-.025])
    anchor('readout','readout',[pivot[0],pivot[1],pivot[2]+.012],'fixed',[0,.16,.987],Y)
    for (const s of signs) for (const f of signs) box('foot.'+s+'.'+f,[s*.114,.012,f*.09-.025],[.038,.024,.038])
    access(.40,.38)
    result.needleAngle=-.28-(state.load/m.capacity)*4.35
  } else if (kind==='handcart') {
    const travel=state.distance,radius=m.wheelRadius
    rigs.travel=hinge(Y,0,O,[0,0,travel])
    const pivot=m.turnPivot
    rigs.frontSteer=compose(rigs.travel,hinge(Y,state.steer,pivot,pivot))
    for (const s of signs) {
      const front=[s*m.wheelTrack*.5,m.wheelCenterY,m.frontZ]
      const rear=[s*m.wheelTrack*.5,m.wheelCenterY,m.rearZ]
      rigs['frontWheel.'+s]=compose(rigs.frontSteer,hinge(X,travel/radius,front,front))
      rigs['rearWheel.'+s]=compose(rigs.travel,hinge(X,travel/radius,rear,rear))
      contact('wheel.front.'+s,[front[0],0,front[2]],'frontSteer',.025)
      contact('wheel.rear.'+s,[rear[0],0,rear[2]],'travel',.025)
      anchor('grip.'+s,'hand',[s*.15,m.handleY,m.handleZ],'frontSteer',Z)
      box('wheel.front.'+s,front,[.065,radius*2,radius*2],'frontWheel.'+s)
      box('wheel.rear.'+s,rear,[.065,radius*2,radius*2],'rearWheel.'+s)
    }
    surface('bed',[0,.208,0],[m.bed[0],m.bed[2]],'travel')
    box('bed',[0,.365,0],m.bed,'travel')
    box('handle',[0,(m.wheelCenterY+m.handleY)*.5,(m.frontZ+m.handleZ)*.5],
      [.45,m.handleY-m.wheelCenterY,m.handleZ-m.frontZ],'frontSteer')
    box('body',[0,.31,0],[m.bed[0]+.12,.36,m.bed[2]+.12],'travel')
    anchor('drawbar','hand',[0,m.handleY,m.handleZ],'frontSteer',Z)
    access(.78,.76,'travel')
    result.wheelAngle=travel/radius
    result.turnRadius=Math.abs(state.steer)<1e-4?null:m.wheelbase/Math.tan(Math.abs(state.steer))
    result.handleHeight=m.handleY
  } else if (kind==='gloves') {
    contact('glove.left',[-m.pairSpacing*.5,0,0],'fixed',.028)
    contact('glove.right',[m.pairSpacing*.5,0,0],'fixed',.028)
    box('pair',[0,size[1]*.5,0],size)
    anchor('left','hand',[-m.pairSpacing*.5,m.palmHeight+.018,.025],'fixed',[-.2,.1,1],Y)
    anchor('right','hand',[m.pairSpacing*.5,m.palmHeight+.018,.025],'fixed',[.2,.1,1],Y)
    access(.3,.48)
  } else if (kind==='milkCan') {
    rigs.can=hinge(Y,0,O,[0,-m.base,0])
    four(m.radius*.76,m.radius*.76,'can',m.base)
    box('can',[0,m.lip*.49,0],[m.radius*2,m.lip,m.radius*2],'can')
    box('lid',[0,.602,0],[m.radius*1.52,.03,m.radius*1.52],'can')
    box('lid.knob',[0,.624,0],[.035,.035,.035],'can')
    for (const s of signs) box('side.handle.'+s,[s*m.radius*1.18,m.handleY,0],[.04,.12,.038],'can')
    anchor('handles','hand',[m.radius*1.28,m.handleY,0],'can',X,Y)
    anchor('mouth','fill',[0,m.lip,0],'can',Y)
    access(.5,.4,'can')
  } else {
    throw new RangeError('Unknown market object '+kind)
  }
  return result
}
