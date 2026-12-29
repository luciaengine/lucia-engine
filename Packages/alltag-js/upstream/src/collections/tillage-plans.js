import { identity, X, Y, Z, O, hinge, compose } from '../math.js'

const signs=[-1,1]
const DOWN=[0,-1,0],AWAY=[0,0,-1]

// Stirrup hoe laid on its blade and butt. The pin height follows from the
// strap corner that bears on the ground at mid swing.
const hoe=(()=>{
  const rake=.8378,arm=.1,strap=[.009,.0012],shaftRadius=.015,pinZ=-.6275,buttZ=.7025
  const pinY=(arm+strap[1])*Math.sin(rake)+strap[0]*Math.cos(rake)
  const end=.97*shaftRadius,pitch=Math.atan2(pinY-end,buttZ-pinZ)
  return {rake,arm,strap,shaftRadius,span:.062,swing:.15,pin:[0,pinY,pinZ],
    butt:[0,end*Math.cos(pitch),buttZ],restZ:buttZ-end*Math.sin(pitch)}
})()

// Twist cultivator: the two lowest tine points and both grips share the ground.
const claw=(()=>{
  const gripRadius=.016,shaftLength=.78,reach=.17,tineRadius=.062
  let lo=0,hi=.2
  for (let i=0;i<48;i++) {
    const p=(lo+hi)/2
    if (gripRadius+(shaftLength+reach)*Math.sin(p)-Math.SQRT1_2*tineRadius*Math.cos(p)<0) lo=p
    else hi=p
  }
  return {pitch:hi,gripRadius,shaftLength,reach,tineRadius,twist:.9,bar:[.34,.0125],barZ:.47}
})()

const roller=(()=>{
  const radius=.17,arm=1.05,gripRadius=.0165,axle=[0,radius,-.44]
  const park=Math.asin((radius-gripRadius)/arm)
  return {radius,width:.46,axle,arm,gripRadius,gripZ:axle[2]+arm*Math.cos(park),
    lift:park+Math.asin((.92-radius)/arm),mass:95}
})()

export const specs={
  handTrowel:{family:'garden',size:[.082,.034,.31],measures:{grip:[.0165,.125],gripZ:.03,head:[.082,.018,.135],headZ:-.0875,dish:.014}},
  pottingScoop:{family:'garden',size:[.1,.056,.3],measures:{grip:[.0165,.115],gripZ:.035,head:[.1,.056,.152],headZ:-.074,dish:.05,capacity:.35}},
  transplantingSpade:{family:'garden',size:[.134,.046,1.08],measures:{blade:[.064,.3],edgeZ:-.54,shaftRadius:.0165,tee:[.13,.017],teeZ:.523}},
  handFork:{family:'garden',size:[.068,.034,.305],measures:{grip:[.0165,.125],gripZ:.03,head:[.07,.012,.11],headZ:-.097,tinePitch:.027,tine:[.0055,.0018,.105]}},
  daisyGrubber:{family:'garden',size:[.034,.034,.36],measures:{grip:[.0165,.12],gripZ:.06,head:[.024,.02,.245],headZ:-.058,fulcrumZ:-.06,prong:.0095}},
  handCultivator:{family:'garden',size:[.086,.048,.29],measures:{grip:[.0165,.125],gripZ:.02,head:[.09,.048,.165],headZ:-.063,tipZ:[-.122,-.145],splay:.039}},
  stirrupHoe:{family:'garden',size:[.144,.094,1.405],state:{swing:.5},measures:hoe},
  seedDibber:{family:'garden',size:[.12,.034,.3],measures:{radius:.017,tipZ:-.15,bellyZ:.02,tee:[.12,.017],teeZ:.133,shoe:.062}},
  bulbPlanter:{family:'garden',size:[.088,.096,.288],state:{squeeze:0},
    measures:{cone:[.03,.0365,.125],edgeZ:-.145,wall:.0015,pivot:[0,.0365,-.008],open:.22,grip:[.014,.1],gripZ:.04,lever:[.056,.0085,.135]}},
  gardenClaw:{family:'garden',size:[.345,.09,.97],measures:claw},
  soilSieve:{family:'garden',size:[.42,.092,.42],measures:{radius:.2045,height:.092,band:.03,meshY:.0115,pitch:.0125,wire:.0009}},
  edgingIron:{family:'garden',size:[.22,.042,1],measures:{blade:[.11,.115],topZ:-.385,shaftRadius:.0165,tee:[.13,.017],teeZ:.483}},
  lawnAerator:{family:'garden',size:[.304,.034,.92],measures:{tine:[.008,.0062,.16],tinePitch:.07,tipZ:-.46,bar:[.28,.016,.03],barZ:-.32,handle:[.3,.0125],gripRadius:.016,handleZ:.444}},
  gardenRoller:{family:'garden',size:[.55,.342,1.226],state:{roll:0,handle:0},measures:roller}
}

// Compact tool lying on its grip belly and working head.
function lying(m,{anchor,contact,box,access}) {
  const [R,len]=m.grip,z=m.gripZ
  contact('grip',[0,0,z+len*.62],'fixed',R)
  anchor('grip','hand',[0,R,z+len*.55],'fixed',AWAY,Y)
  box('handle',[0,R,z+len*.5],[2*R,2*R,len])
  box('head',[0,m.head[1]*.5,m.headZ],m.head)
  access(.4,.4)
}
// Long tool laid down on its head and a wooden cross grip.
function teeHandled(m,head,{anchor,contact,box,access}) {
  const [w,r]=m.tee
  for (const s of signs) contact('tee.'+s,[s*w*.36,0,m.teeZ],'fixed',r)
  anchor('grip','hand',[0,r,m.teeZ],'fixed',AWAY,Y)
  box('tee',[0,r,m.teeZ],[w,2*r,2*r])
  box('shaft',[0,.022,(head+m.teeZ)*.5],[.04,.044,m.teeZ-head])
  access(.5,.6)
}

export function pose(plan,state,api) {
  const {result,rigs,anchor,contact,box,surface,access,spaces}=api
  const {kind,measures:m,size}=plan
  if (!rigs.fixed) rigs.fixed=identity

  if (kind==='handTrowel') {
    lying(m,api)
    contact('blade',[0,0,-.08],'fixed',.02)
    anchor('tip','tool',[0,.004,-.155],'fixed',AWAY,Y)
  } else if (kind==='pottingScoop') {
    lying(m,api)
    contact('bowl',[0,0,-.06],'fixed',.02)
    anchor('bowl','cargo',[0,.012,-.07],'fixed',Y,AWAY)
    anchor('nose','tool',[0,.014,-.15],'fixed',AWAY,Y)
  } else if (kind==='transplantingSpade') {
    teeHandled(m,-.24,api)
    for (const s of signs) contact('blade.'+s,[s*.012,0,m.edgeZ+.14],'fixed',.012)
    anchor('tread','foot',[.043,.012,-.243],'fixed',AWAY,Y)
    anchor('edge','tool',[0,.002,m.edgeZ],'fixed',AWAY,Y)
    box('blade',[0,.007,m.edgeZ+m.blade[1]*.5],[2*m.blade[0],.014,m.blade[1]])
  } else if (kind==='handFork') {
    lying(m,api)
    for (const s of signs) contact('tine.'+s,[s*m.tinePitch,0,-.1],'fixed',.005)
    anchor('tines','tool',[0,.008,-.15],'fixed',AWAY,Y)
  } else if (kind==='daisyGrubber') {
    lying(m,api)
    contact('fulcrum',[0,0,m.fulcrumZ],'fixed',.005)
    anchor('fork','tool',[0,.009,-.18],'fixed',AWAY,Y)
    anchor('fulcrum','support',[0,0,m.fulcrumZ],'fixed',DOWN,AWAY)
  } else if (kind==='handCultivator') {
    lying(m,api)
    contact('tine.0',[0,0,m.tipZ[1]],'fixed',.003)
    for (const s of signs) contact('tine.'+s,[s*m.splay,0,m.tipZ[0]],'fixed',.003)
    anchor('tines','tool',[0,0,m.tipZ[1]],'fixed',DOWN,AWAY)
  } else if (kind==='stirrupHoe') {
    // The strap rocks on its pin. The whole hoe then pitches about the butt
    // until the lower strap corner bears on the ground again.
    const {pin,arm,strap,rake,span}=m,delta=(state.swing-.5)*2*m.swing
    const d=[-Math.sin(rake),-Math.cos(rake)],w=[-Math.cos(rake),Math.sin(rake)]
    const c=Math.cos(delta),s=Math.sin(delta)
    const corners=signs.map(k=>{
      const y=(arm+strap[1])*d[0]+k*strap[0]*w[0],z=(arm+strap[1])*d[1]+k*strap[0]*w[1]
      return {local:[0,pin[1]+y,pin[2]+z],y:pin[1]+y*c-z*s,z:pin[2]-m.restZ+y*s+z*c}
    })
    const low=e=>Math.min(...corners.map(q=>q.y*Math.cos(e)-q.z*Math.sin(e)))
    let lo=-.12,hi=.12
    for (let i=0;i<44;i++) {
      const mid=(lo+hi)/2
      if (low(mid)<0) lo=mid
      else hi=mid
    }
    const pitch=(lo+hi)/2,rest=[0,0,m.restZ]
    rigs.shaft=hinge(X,pitch,rest,rest)
    rigs.stirrup=compose(rigs.shaft,hinge(X,delta,pin,pin))
    const corner=corners.reduce((a,q)=>q.y*Math.cos(pitch)-q.z*Math.sin(pitch)<a.y*Math.cos(pitch)-a.z*Math.sin(pitch)?q:a)
    for (const k of signs) contact('blade.'+k,[k*span*.7,corner.local[1],corner.local[2]],'stirrup',.004)
    contact('butt',rest,'shaft',m.shaftRadius)
    anchor('grip','hand',[0,m.butt[1]+.012,m.butt[2]-.26],'shaft',AWAY,Y)
    anchor('lower','hand',[0,m.butt[1]+.036,m.butt[2]-.74],'shaft',AWAY,Y)
    anchor('pivot','joint',pin,'shaft',X,Y)
    anchor('blade','tool',[0,pin[1]+arm*d[0],pin[2]+arm*d[1]],'stirrup',[0,d[0],d[1]],[0,-w[0],-w[1]])
    box('shaft',[0,(pin[1]+m.butt[1])*.5,(pin[2]+m.butt[2])*.5],[.04,pin[1]+.02,m.butt[2]-pin[2]],'shaft')
    box('stirrup',[0,pin[1]+arm*.5*d[0],pin[2]+arm*.5*d[1]],[2*span+.016,arm*Math.sin(rake)+.02,arm*Math.cos(rake)+.03],'stirrup')
    box('stroke',[0,.05,pin[2]-.2],[.3,.1,.7],'fixed',spaces)
    access(.5,.6)
    result.swingAngle=delta
    result.pitch=pitch
  } else if (kind==='seedDibber') {
    const [w,r]=m.tee
    contact('belly',[0,0,m.bellyZ],'fixed',m.radius)
    for (const s of signs) contact('tee.'+s,[s*w*.36,0,m.teeZ],'fixed',r)
    anchor('grip','hand',[0,r,m.teeZ],'fixed',AWAY,Y)
    anchor('point','tool',[0,m.radius,m.tipZ],'fixed',AWAY,Y)
    box('body',[0,m.radius,(m.tipZ+m.teeZ)*.5],[2*m.radius,2*m.radius,m.teeZ-m.tipZ])
    box('tee',[0,r,m.teeZ],[w,2*r,2*r])
    access(.4,.4)
  } else if (kind==='bulbPlanter') {
    // Clamshell cutter. Squeezing the lever towards the fixed grip lifts the
    // upper half shell about the two ear rivets and drops the soil plug.
    const [r0,r1,len]=m.cone,[R,gl]=m.grip,angle=state.squeeze*m.open
    rigs.jaw=hinge(X,angle,m.pivot,m.pivot)
    const mid=m.edgeZ+len*.5,[ly,lz0,lz1]=m.lever
    const leverY=z=>ly+(z-lz0)*Math.tan(m.open)
    contact('cone',[0,0,mid],'fixed',.02)
    contact('grip',[0,0,m.gripZ+gl*.62],'fixed',R)
    anchor('grip','hand',[0,R,m.gripZ+gl*.55],'fixed',AWAY,Y)
    anchor('lever','hand',[0,leverY(.09),.09],'jaw',[0,-Math.sin(m.open),-Math.cos(m.open)],Y)
    for (const s of signs) anchor('pivot.'+s,'joint',[s*.0377,m.pivot[1],m.pivot[2]],'fixed',X,Y)
    anchor('mouth','tool',[0,r0,m.edgeZ],'fixed',AWAY,Y)
    anchor('plug','cargo',[0,(r0+r1)*.5,mid],'fixed',AWAY,Y)
    box('cutter',[0,r1*.5,mid+.006],[2*r1+.004,r1,len+.012])
    box('jaw',[0,r1*1.5,mid+.006],[2*r1+.008,r1,len+.012],'jaw')
    box('handle',[0,R,m.gripZ+gl*.5],[2*R,2*R,gl])
    box('lever',[0,leverY((lz0+lz1)*.5),(lz0+lz1)*.5],[.026,.05,lz1-lz0],'jaw')
    box('release',[0,.07,mid],[.12,.14,len+.04],'fixed',spaces)
    access(.4,.4)
    result.jawAngle=angle
    result.opening=2*Math.sin(angle/2)*(m.pivot[2]-m.edgeZ)
  } else if (kind==='gardenClaw') {
    const p=m.pitch,a=[0,Math.sin(p),-Math.cos(p)],reach=m.shaftLength+m.reach
    const tipY=m.gripRadius+reach*a[1],tipZ=m.barZ+reach*a[2],r=m.tineRadius*Math.SQRT1_2
    for (const s of signs) {
      contact('tip.'+s,[s*r,tipY-r*Math.cos(p),tipZ-r*Math.sin(p)],'fixed',.003)
      contact('grip.'+s,[s*.12,0,m.barZ],'fixed',m.gripRadius)
      anchor('grip.'+s,'hand',[s*.12,m.gripRadius,m.barZ],'fixed',[s,0,0],Y)
    }
    anchor('head','tool',[0,tipY,tipZ],'fixed',a,[0,Math.cos(p),Math.sin(p)])
    box('bar',[0,m.gripRadius,m.barZ],[m.bar[0]+.004,2*m.gripRadius,2*m.gripRadius])
    box('shaft',[0,m.gripRadius+m.shaftLength*.5*a[1],m.barZ+m.shaftLength*.5*a[2]],[.03,.06,m.shaftLength])
    box('head',[0,tipY-.002,tipZ+m.reach*.5],[2*m.tineRadius+.01,2*m.tineRadius+.01,m.reach+.03])
    box('twist',[0,.2,tipZ+.05],[.5,.4,.5],'fixed',spaces)
    access(.5,.6)
  } else if (kind==='soilSieve') {
    const r=m.radius+.003
    for (const s of signs) {
      contact('rim.x.'+s,[s*r,0,0],'fixed',.006)
      contact('rim.z.'+s,[0,0,s*r],'fixed',.006)
      anchor('grip.'+s,'hand',[s*m.radius,m.height*.62,0],'fixed',[s,0,0],Y)
    }
    anchor('load','cargo',[0,m.meshY+.002,0],'fixed',Y,Z)
    surface('mesh',[0,m.meshY+.001,0],[m.radius*1.36,m.radius*1.36])
    box('hoop',[0,size[1]*.5,0],size)
    box('shake',[0,.2,0],[.7,.4,.7],'fixed',spaces)
    access(.5,.5)
  } else if (kind==='edgingIron') {
    teeHandled(m,m.topZ,api)
    for (const s of signs) contact('blade.'+s,[s*.06,0,m.topZ-.035],'fixed',.012)
    anchor('tread','foot',[.05,.016,m.topZ+.0015],'fixed',AWAY,Y)
    anchor('edge','tool',[0,.0015,m.topZ-m.blade[1]],'fixed',AWAY,Y)
    box('blade',[0,.008,m.topZ-m.blade[1]*.5],[2*m.blade[0],.016,m.blade[1]])
  } else if (kind==='lawnAerator') {
    const [r,,len]=m.tine,g=m.gripRadius
    for (const s of signs) {
      contact('tine.'+s,[s*m.tinePitch*1.5,0,m.tipZ+len*.4],'fixed',r)
      contact('grip.'+s,[s*.11,0,m.handleZ],'fixed',g)
      anchor('grip.'+s,'hand',[s*.11,g,m.handleZ],'fixed',[s,0,0],Y)
    }
    anchor('tread','foot',[.07,m.bar[1]*.5,m.barZ+m.bar[2]*.5],'fixed',AWAY,Y)
    anchor('tines','tool',[0,r,m.tipZ],'fixed',AWAY,Y)
    box('head',[0,m.bar[1]*.5,(m.tipZ+m.barZ+m.bar[2]*.5)*.5],[m.bar[0],m.bar[1],m.barZ+m.bar[2]*.5-m.tipZ])
    box('shaft',[0,.014,(m.barZ+m.handleZ)*.5],[.03,.028,m.handleZ-m.barZ])
    box('handle',[0,g,m.handleZ],[m.handle[0]+.004,2*g,2*g])
    access(.5,.6)
  } else if (kind==='gardenRoller') {
    // One unit of roll is a full drum revolution pushed away from the operator.
    const {radius:R,axle,gripZ,gripRadius:g}=m,travel=-state.roll*2*Math.PI*R
    const raise=state.handle*m.lift
    rigs.travel=hinge(Y,0,O,[0,0,travel])
    rigs.drum=compose(rigs.travel,hinge(X,travel/R,axle,axle))
    rigs.frame=compose(rigs.travel,hinge(X,-raise,axle,axle))
    for (const s of signs) {
      contact('drum.'+s,[s*m.width*.33,0,axle[2]],'travel',.03)
      anchor('bearing.'+s,'joint',[s*.252,axle[1],axle[2]],'travel',X,Y)
    }
    contact('grip',[0,0,gripZ],'frame',g,state.handle===0)
    anchor('grip','hand',[0,g,gripZ],'frame',AWAY,Y)
    anchor('axle','joint',axle,'travel',X,Y)
    box('drum',axle,[m.width,2*R,2*R],'travel')
    box('shaft',axle,[.55,.034,.034],'drum')
    box('frame',[0,(axle[1]+g)*.5,(axle[2]+gripZ)*.5+.1],[.53,.2,gripZ-axle[2]-.17],'frame')
    box('operator',[0,.9,gripZ+.38],[.7,1.8,.7],'travel',spaces)
    box('path',[0,R,axle[2]-R-.5],[m.width+.1,2*R,1],'travel',spaces)
    result.travel=travel
    result.drumAngle=travel/R
    result.handleHeight=axle[1]+Math.sin(raise-Math.asin((R-g)/m.arm))*m.arm
  } else {
    throw new RangeError('Unknown tillage object '+kind)
  }
  return result
}
