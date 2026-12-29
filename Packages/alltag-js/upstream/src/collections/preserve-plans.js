import { X, Y, Z, O, add, hinge } from '../math.js'

// Preserving harvest and pantry goods, Southern Palatinate around 1980.
// Width across X, height along Y, depth along Z. Every item stands on y=0.
export const specs = {
  preservingJar: {family:'market',size:[.11,.146,.116],
    measures:{radius:.05,rim:.131,mouth:.039,lidTop:.1455,clipX:.0548,fill:.112,capacity:1}},
  bailJar: {family:'market',size:[0.118,0.169,0.116],state:{open:0},
    measures:{radius:.058,neck:.042,rim:.156,mouth:.034,lidTop:.1685,hinge:[0,.1605,-.052],latch:[0,.139,.0475],
      latchAngle:2,lidAngle:1.9,fill:.117,capacity:1}},
  stonewareCrock: {family:'market',size:[.292,.291,.236],
    measures:{radius:.118,foot:.085,lip:.264,seat:.246,mouth:.0815,lidTop:.291,handleY:.205,handleReach:.138,glaze:.14,capacity:5}},
  preservingPan: {family:'market',size:[.35,.142,.41],state:{bail:0},
    measures:{radius:.17,base:.117,rim:.1175,bailY:.1,bailWidth:.172,bailRise:.2,foldAngle:1.42,lip:.04,capacity:9}},
  cabbageCutter: {family:'market',size:[.2,.151,.62],state:{slide:0},
    measures:{length:.62,width:.2,board:.018,batten:.012,rail:[.022,.035],box:[.154,.12,.17],start:.18,travel:.36,
      window:[.13,-.04,.045]}},
  pickingBasket: {family:'market',size:[.36,.28,.45],state:{bail:0},
    measures:{radius:.16,base:.1,height:.2,bailY:.185,bailWidth:.172,bailRise:.22,foldAngle:1.35,capacity:10}},
  fermenter: {family:'market',size:[.35,.394,.3],state:{lid:0},
    measures:{radius:.15,collar:.1215,channel:[.1215,.143],channelY:.305,water:.322,lip:.34,lidTop:.394,
      knob:[0,.394,0],lift:.14,tilt:.4,handleY:.24,handleReach:.175,capacity:10}},
  pickleWeight: {family:'market',size:[.22,.022,.226],
    measures:{radius:.11,thickness:.022,gap:.006,hole:.018,notch:.012}},
  honeyPot: {family:'market',size:[.116,.19,.116],
    measures:{radius:.058,lip:.098,mouth:.04,seat:.089,lidTop:.1145,dipperTilt:.296,dipperBase:[.012,.034,0],
      dipperLength:.16,fill:.068,capacity:.5}},
  flourTin: {family:'market',size:[.175,.2015,.186],state:{lid:0},
    measures:{radius:.085,collar:.081,body:.176,rim:.19,lidTop:.2015,hinge:[0,.187,-.0915],lidAngle:1.9,flour:.141,capacity:2.5}},
  breadBox: {family:'market',size:[.4,.208,.27],state:{lid:0},
    measures:{width:.4,depth:.26,height:.208,feet:.008,pivot:[0,.068,-.01],arc:.14,lidRadius:.135,lidAngle:1}},
  jamFunnel: {family:'market',size:[0.191,0.09,0.157],
    measures:{mouth:.075,throat:.031,neck:.035,height:.088,insert:[.021,.045,.069],handleReach:.112}},
  peaSheller: {family:'market',size:[.2,.158,.13],state:{turn:0},
    measures:{base:[.15,.11],baseY:.018,cheekX:.058,upper:[0,.108,0],lower:[0,.068,0],roller:.019,rollerLength:.1,
      gear:.02,teeth:14,gearX:-.07,crank:.07,crankX:.084}},
  fruitMill: {family:'market',size:[0.427,0.232,0.224],state:{turn:0},
    measures:{radius:.11,rim:.146,sieveY:.046,sieveRadius:.0755,legRadius:.09,spindle:[.05,.19],crank:.095,
      knob:[.188,.232],handle:-.27,ear:.158}},
}

const TAU=Math.PI*2
const clamp=v=>Math.min(1,Math.max(0,v))

// Three-point ring of ground supports, as a turned foot ring rests in use.
function tripod(contact,r,rig='fixed',phase=Math.PI/2,radius=.012) {
  for (let i=0;i<3;i++) {
    const a=phase+i*TAU/3
    contact('foot.'+i,[r*Math.cos(a),0,r*Math.sin(a)],rig,radius)
  }
}

export function pose(plan,state,{result,rigs,anchor,contact,four,box,surface,access,spaces}) {
  const {kind,measures:m}=plan
  if (kind==='preservingJar') {
    tripod(contact,m.radius*.76)
    box('jar',[0,m.rim/2,0],[2*m.radius+.004,m.rim,2*m.radius+.004])
    box('lid',[0,(m.rim+m.lidTop)/2,0],[2*m.clipX+.002,m.lidTop-m.rim+.008,.106])
    surface('lid',[0,m.lidTop,0],[.05,.05])
    anchor('grip','hand',[0,m.rim*.52,m.radius],'fixed',Z,Y)
    anchor('stack','stack',[0,m.lidTop,0])
    for (const s of [-1,1]) anchor('clip.'+s,'hand',[s*m.clipX,m.rim+.002,0],'fixed',[s,0,0],Y)
    anchor('tab','hand',[0,m.rim+.0012,.06],'fixed',Z,Y)
    access(.3,.3)
    result.capacity=m.capacity
    result.sealed=true
  } else if (kind==='bailJar') {
    // One control: the front latch swings forward first, then the lid lifts on its wire hinge.
    const t=state.open,latch=clamp(t/.45)*m.latchAngle,lid=clamp((t-.45)/.55)*m.lidAngle
    rigs.latch=hinge(X,latch,m.latch,m.latch)
    rigs.lid=hinge(X,-lid,m.hinge,m.hinge)
    tripod(contact,m.radius*.78)
    box('jar',[0,m.rim/2,0],[2*m.radius,m.rim,2*m.radius])
    box('lid',[0,(m.rim+m.lidTop)/2,-.002],[.098,m.lidTop-m.rim,.104],'lid')
    // The crossbar of the latch sits 28.3 mm above its pivot, over the lid tab.
    const crossbar=m.latch[1]+.0283
    box('latch',[0,(m.latch[1]+crossbar)/2,m.latch[2]+.004],[.026,crossbar-m.latch[1]+.004,.012],'latch')
    anchor('grip','hand',[0,.06,m.radius],'fixed',Z,Y)
    anchor('latch','hand',[0,crossbar+.001,m.latch[2]+.006],'latch',Z,Y)
    anchor('lid','hand',[0,m.lidTop-.004,.046],'lid',Z,Y)
    anchor('hinge','joint',m.hinge,'fixed',X)
    anchor('pivot','joint',m.latch,'fixed',X)
    if (lid>1) anchor('mouth','fill',[0,m.rim,0],'fixed',Y,Z)
    access(.3,.3)
    box('swing',[0,m.rim+.055,-.03],[.1,.11,.13],'fixed',spaces)
    result.latchAngle=latch
    result.lidAngle=lid
    result.sealed=t===0
  } else if (kind==='stonewareCrock') {
    tripod(contact,m.foot*.96)
    box('body',[0,m.lip/2,0],[2*m.radius,m.lip,2*m.radius])
    for (const s of [-1,1]) {
      box('handle.'+s,[s*(m.handleReach-.017),m.handleY,0],[.042,.03,.07])
      anchor('handle.'+s,'hand',[s*m.handleReach,m.handleY,0],'fixed',[s,0,0],Y)
    }
    box('lid',[0,(m.seat+m.lidTop)/2,0],[2*m.mouth,m.lidTop-m.seat,2*m.mouth])
    anchor('knob','hand',[0,m.lidTop,0],'fixed',Y,Z)
    anchor('mouth','fill',[0,m.lip,0],'fixed',Y,Z)
    surface('seat',[0,m.seat,0],[2*m.mouth*.7,2*m.mouth*.7])
    access(.4,.4)
    result.capacity=m.capacity
  } else if (kind==='preservingPan') {
    const angle=-(1-state.bail)*m.foldAngle,pivot=[0,m.bailY,0]
    rigs.bail=hinge(X,angle,pivot,pivot)
    tripod(contact,m.base*.86)
    box('pan',[0,(m.rim+.004)/2,.02],[2*m.radius+.012,m.rim+.004,2*m.radius+.05])
    box('bail',[0,m.bailY+(m.bailRise+.012)/2,0],[2*m.bailWidth+.008,m.bailRise+.012,.026],'bail')
    anchor('grip','hand',[0,m.bailY+m.bailRise,0],'bail',X,Y)
    for (const s of [-1,1]) anchor('lug.'+s,'joint',[s*(m.bailWidth-.006),m.bailY,0],'fixed',X)
    anchor('mouth','fill',[0,m.rim,0],'fixed',Y,Z)
    anchor('lip','outlet',[0,m.rim+.006,m.radius+m.lip*.8],'fixed',[0,-.26,.966],Y)
    surface('floor',[0,.0075,0],[.19,.19])
    access(.45,.5)
    result.bailAngle=angle
  } else if (kind==='cabbageCutter') {
    const dz=-state.slide*m.travel,top=m.batten+m.board,[bw,bh,bd]=m.box
    rigs.carriage=hinge(Y,0,O,[0,0,dz])
    four(m.width*.42,m.length*.42)
    box('board',[0,(top+m.rail[1])/2,0],[m.width,top+m.rail[1],m.length])
    box('carriage',[0,top+.0005+bh/2,m.start],[bw,bh,bd],'carriage')
    surface('board',[0,top,(m.start+m.window[2])/2+.04],[bw-.02,m.length*.3])
    anchor('push','hand',[0,top+bh,m.start+bd/2-.005],'carriage',Z,Y)
    anchor('feed','cargo',[0,top,m.start],'carriage',Y,Z)
    anchor('hang','mount',[0,top,-m.length/2+.013],'fixed',Y,[0,0,-1])
    anchor('blades','cut',[0,top,(m.window[1]+m.window[2])/2],'fixed',Y,Z)
    anchor('chute','outlet',[0,m.batten,(m.window[1]+m.window[2])/2],'fixed',[0,-1,0],Z)
    access(.45,.4)
    box('stroke',[0,top+.09,0],[bw,.18,m.length],'fixed',spaces)
    result.carriageZ=m.start+dz
  } else if (kind==='pickingBasket') {
    const angle=-(1-state.bail)*m.foldAngle,pivot=[0,m.bailY,0]
    rigs.bail=hinge(X,angle,pivot,pivot)
    tripod(contact,m.base*.92)
    box('body',[0,(m.height+.008)/2,0],[2*m.radius+.016,m.height+.008,2*m.radius+.016])
    box('bail',[0,m.bailY+(m.bailRise+.05)/2,0],[2*m.bailWidth+.01,m.bailRise+.05,.04],'bail')
    anchor('grip','hand',[0,m.bailY+m.bailRise,0],'bail',X,Y)
    anchor('hook','mount',[0,m.bailY+m.bailRise+.045,.015],'bail',Y,Z)
    anchor('rim','edge',[0,m.height,0])
    anchor('load','cargo',[0,.026,0],'fixed',Y,Z)
    access(.4,.45)
    result.bailAngle=angle
    result.capacity=m.capacity
  } else if (kind==='fermenter') {
    // Lifted by the knob: the lid rises clear of the water seal and tips towards the user.
    const t=state.lid
    rigs.lid=hinge(X,-m.tilt*t,m.knob,add(m.knob,[0,m.lift*t,0]))
    tripod(contact,m.radius*.88)
    box('body',[0,m.lip/2,0],[2*m.radius+.002,m.lip,2*m.radius+.002])
    for (const s of [-1,1]) {
      box('handle.'+s,[s*(m.handleReach-.015),m.handleY+.009,0],[.03,.018,.09])
      anchor('handle.'+s,'hand',[s*(m.handleReach-.006),m.handleY+.009,0],'fixed',[s,0,0],Y)
    }
    box('lid',[0,(m.channelY+m.lidTop)/2,0],[.273,m.lidTop-m.channelY,.273],'lid')
    anchor('knob','hand',m.knob,'lid',Y,Z)
    anchor('channel','fill',[0,m.water,(m.channel[0]+m.channel[1])/2],'fixed',Y,Z)
    if (t>.25) anchor('mouth','fill',[0,.33,0],'fixed',Y,Z)
    access(.45,.45)
    result.sealed=t===0
    result.capacity=m.capacity
  } else if (kind==='pickleWeight') {
    for (const s of [-1,1]) for (const f of [-1,1]) {
      contact('stone.'+s+'.'+f,[f*m.radius*.55,0,s*(m.gap*.5+m.radius*.42)],'fixed',.02)
    }
    box('stones',[0,m.thickness/2,0],[2*m.radius,m.thickness,2*m.radius+m.gap])
    surface('top',[0,m.thickness,0],[m.radius*1.4,m.radius*1.4])
    for (const s of [-1,1]) anchor('lift.'+s,'hand',[0,m.thickness,s*(m.gap*.5+m.hole*.6)],'fixed',Y,[0,0,s])
    anchor('rim.front','hand',[0,m.thickness*.5,m.radius+m.gap*.5],'fixed',Z,Y)
    access(.3,.3)
  } else if (kind==='honeyPot') {
    const tilt=m.dipperTilt,d=[Math.sin(tilt),Math.cos(tilt),0]
    const end=add(m.dipperBase,d.map(v=>v*m.dipperLength))
    tripod(contact,m.radius*.7)
    box('pot',[0,m.lip/2,0],[2*m.radius,m.lip,2*m.radius])
    box('lid',[0,(m.lip+m.lidTop)/2,0],[.096,m.lidTop-m.lip,.096])
    box('dipper',[(m.dipperBase[0]+end[0])/2+.004,(m.lip+end[1])/2,0],[.04,end[1]-m.lip,.014])
    anchor('dipper','hand',end,'fixed',d,[-d[1],d[0],0])
    anchor('knob','hand',[0,m.lidTop,0],'fixed',Y,Z)
    anchor('grip','hand',[0,m.lip*.5,m.radius],'fixed',Z,Y)
    access(.3,.3)
    result.capacity=m.capacity
  } else if (kind==='flourTin') {
    const angle=-state.lid*m.lidAngle
    rigs.lid=hinge(X,angle,m.hinge,m.hinge)
    tripod(contact,m.radius-.002)
    box('tin',[0,m.rim/2,0],[2*m.radius,m.rim,2*m.radius])
    box('lid',[0,(m.lidTop+.178)/2,0],[2*m.radius+.004,m.lidTop-.178,2*m.radius+.004],'lid')
    anchor('tab','hand',[0,.184,m.radius+.008],'lid',Z,Y)
    anchor('grip','hand',[0,m.body*.55,m.radius],'fixed',Z,Y)
    anchor('hinge','joint',m.hinge,'fixed',X)
    if (state.lid>.5) anchor('mouth','fill',[0,m.rim,0],'fixed',Y,Z)
    surface('lid',[0,m.lidTop,0],[.12,.12],'lid')
    access(.35,.35)
    box('swing',[0,m.lidTop+.07,-.05],[.18,.15,.17],'fixed',spaces)
    result.lidAngle=-angle
    result.capacity=m.capacity
  } else if (kind==='breadBox') {
    const angle=-state.lid*m.lidAngle,p=m.pivot
    rigs.lid=hinge(X,angle,p,p)
    four(m.width/2-.03,m.depth/2-.03)
    box('box',[0,m.height/2,0],[m.width,m.height,m.depth])
    box('lid',[0,p[1]+m.lidRadius*.5,p[2]+m.lidRadius*.5],[m.width-.006,m.lidRadius,m.lidRadius],'lid')
    anchor('pull','hand',[0,p[1]+.007,p[2]+m.lidRadius+.011],'lid',Z,Y)
    anchor('loaf','cargo',[0,m.feet+.0012,-.03],'fixed',Y,Z)
    surface('top',[0,m.height,(p[2]-m.depth/2)/2],[m.width,p[2]+m.depth/2])
    access(.45,.5)
    result.lidAngle=-angle
    result.opening=Math.max(0,p[1]+m.lidRadius*Math.cos(Math.PI/2-state.lid*m.lidAngle)-p[1])
  } else if (kind==='jamFunnel') {
    tripod(contact,m.throat-.0004,'fixed',Math.PI/2,.006)
    box('funnel',[0,m.height/2,0],[2*m.mouth+.004,m.height,2*m.mouth+.004])
    box('handle',[m.mouth+.02,.07,0],[.04,.03,.014])
    anchor('handle','hand',[m.handleReach-.006,.07,0],'fixed',X,Y)
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('spout','outlet',[0,0,0],'fixed',[0,-1,0],Z)
    anchor('insert','hand',[0,m.insert[2]+.012,0],'fixed',Y,Z)
    anchor('hang','mount',[m.handleReach-.004,.062,0],'fixed',Z,Y)
    access(.3,.3)
  } else if (kind==='peaSheller') {
    const a=state.turn*TAU
    rigs.crank=hinge(X,-a,m.upper,m.upper)
    rigs.roller=hinge(X,a,m.lower,m.lower)
    four(m.base[0]/2-.01,m.base[1]/2-.01)
    box('frame',[0,.078,0],[.15,.156,.11])
    box('gears',[m.gearX,(m.lower[1]+m.upper[1])/2,0],[.012,.09,.05])
    box('crank',[m.crankX+.017,m.upper[1]-m.crank/2,0],[.04,m.crank+.03,.03],'crank')
    anchor('handle','hand',[m.crankX+.022,m.upper[1]-m.crank,0],'crank',X,Y)
    anchor('feed','cargo',[0,.13,.052],'fixed',[0,-.6,-.8],Y)
    anchor('peas','outlet',[0,.03,.07],'fixed',[0,-1,0],Z)
    anchor('pods','outlet',[0,.08,-.05],'fixed',[0,0,-1],Y)
    for (const s of [-1,1]) anchor('screw.'+s,'mount',[s*.066,m.baseY,0],'fixed',[0,-1,0],Z)
    access(.4,.4)
    box('sweep',[m.crankX+.02,m.upper[1],0],[.045,2*m.crank+.03,2*m.crank+.03],'fixed',spaces)
    result.rollerAngle=a
  } else if (kind==='fruitMill') {
    const a=-state.turn*TAU
    rigs.rotor=hinge(Y,a,O,O)
    for (const [i,deg] of [30,150,270].entries()) {
      const t=deg*Math.PI/180
      contact('leg.'+i,[m.legRadius*Math.cos(t),0,m.legRadius*Math.sin(t)],'fixed',.007)
    }
    box('bowl',[0,m.rim/2,0],[2*m.radius+.008,m.rim+.004,2*m.radius+.008])
    box('handle',[(m.handle-m.radius)/2,.145,0],[-m.handle-m.radius,.03,.03])
    box('ear',[m.ear-.02,.135,0],[.05,.03,.02])
    box('crank',[m.crank/2,(m.knob[0]+m.knob[1])/2-.005,0],[m.crank+.03,m.knob[1]-m.knob[0]+.01,.03],'rotor')
    anchor('handle','hand',[m.handle+.04,.152,0],'fixed',[-1,0,0],Y)
    anchor('knob','hand',[m.crank,(m.knob[0]+m.knob[1])/2,0],'rotor',Y,X)
    anchor('ear','support',[m.ear,.112,0],'fixed',[0,-1,0],X)
    anchor('hopper','fill',[0,m.rim,0],'fixed',Y,Z)
    anchor('outlet','outlet',[0,m.sieveY-.002,0],'fixed',[0,-1,0],Z)
    access(.4,.45)
    box('sweep',[0,(m.knob[0]+m.knob[1])/2,0],[2*m.crank+.04,m.knob[1]-m.knob[0]+.01,2*m.crank+.04],'fixed',spaces)
    result.bladeAngle=a
  } else {
    throw new RangeError('Unknown preserving object '+kind)
  }
  return result
}
