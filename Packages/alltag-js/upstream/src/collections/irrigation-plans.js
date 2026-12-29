import { X, Y, Z, O, add, mul, unit, hinge, compose, identity } from '../math.js'

// Portable irrigation gear of a wine village yard around 1980. Metres, +Y up,
// +Z towards the operator or the outlet, X across. Every object rests on y=0.
// Lying fittings sit on their largest turned rings, so axisY equals that radius.
export const specs = {
  rotarySprinkler: {family:'garden',size:[.33,.24,.43],state:{spin:0},
    measures:{padRadius:.16,pivot:[0,.2,0],arm:.145,arms:3,inlet:[0,.062,-.075],stub:.15}},
  impactSprinkler: {family:'garden',size:[.58,.866,.51],state:{sweep:.5,beat:0},
    measures:{footRadius:.3,hub:[0,.56,0],pivot:[0,.745,0],sector:5.2,armTravel:.6,pitch:.47,reach:.09,inlet:[0,.5,-.085]}},
  fanSprinkler: {family:'garden',size:[.19,.118,.5],state:{rock:.5},
    measures:{pivot:[0,.075,0],bar:.33,arch:.028,swing:.87,runner:[.075,.2],inlet:[0,.075,-.29],jets:13}},
  brassNozzle: {family:'garden',size:[.038,.038,.112],state:{twist:0},
    measures:{axisY:.019,inlet:-.052,tip:.06,travel:.006,turns:1.5,bore:.0035}},
  hoseGun: {family:'garden',size:[.18,.028,.17],state:{squeeze:0},
    measures:{axisY:.014,pin:[.016,.014,-.04],throw:.38,arm:.016,muzzle:.095,butt:[.118,.013,-.014]}},
  hoseSplitter: {family:'garden',size:[.102,.058,.138],state:{left:1,right:0},
    measures:{axisY:.019,branch:.42,valve:.042,outlet:.085,inlet:-.055,lever:.036}},
  tapKey: {family:'garden',size:[.15,.028,.24],
    measures:{axisY:.014,shaft:.17,handle:.15,socket:.011,depth:.022}},
  wateringLance: {family:'garden',size:[.125,.06,.97],state:{lever:0},
    measures:{axisY:.027,valve:[0,.027,-.3],grip:[-.45,-.335],rose:[.075,.027,.47],neck:.785,roseRadius:.027,inlet:-.475}},
  hoseCoupling: {family:'garden',size:[.042,.042,.3],state:{screw:0},
    measures:{axisY:.021,travel:.012,turns:3,stub:.15}},
  footValve: {family:'garden',size:[.096,.235,.19],state:{lever:0},
    measures:{base:.045,seat:.082,pin:[0,.128,.048],throw:.6,lift:.012,tail:.235,arm:.08}},
  wellBucket: {family:'garden',size:[.34,.35,.34],state:{bail:0},
    measures:{radius:.125,topRadius:.146,base:.03,lip:.3,pivot:[0,.322,0],bailRadius:.162,rest:1.98,capacity:13,staves:16}},
  fieldSprayer: {family:'garden',size:[.47,.63,.62],state:{pump:0},
    measures:{tank:[.165,.09],section:3.2,skirt:.06,shoulder:.44,top:.505,pivot:[.192,.11,.05],crank:.06,rod:.07,throw:.5,
      grip:[.222,.3,.4],lance:[-.188,.08,0],capacity:15}},
  compressionSprayer: {family:'garden',size:[.27,.58,.22],state:{pump:0},
    measures:{radius:.085,shoulder:.34,top:.4,handleY:.47,stroke:.2,lance:[-.118,.06,0],capacity:5}},
  dripCan: {family:'garden',size:[.3,.365,.33],state:{valve:0},
    measures:{radius:.1,base:.124,lip:.36,capacity:7,standRadius:.14,cock:[0,.142,.122],tip:[0,.07,.165]}}
}

const signs=[-1,1], tau=Math.PI*2
const slide=v=>hinge(Y,0,O,v)
// Tripod feet: one towards `first`, the others 120° apart, as [x,z] on the ground.
const tripod=(r,first)=>[0,1,2].map(i=>{
  const a=first+i*tau/3
  return [r*Math.cos(a),r*Math.sin(a)]
})

// Slider crank of the knapsack pump. The crank pin turns with the lever, the
// crosshead stays on the plunger line and the rod keeps its length.
function linkage(m,t) {
  const [x,y,z]=m.pivot, angle=m.throw*t
  const rest=[x,y,z-m.crank], pin=[x,y+m.crank*Math.sin(angle),z-m.crank*Math.cos(angle)]
  const lean=rest[2]-pin[2], rise=Math.sqrt(m.rod*m.rod-lean*lean)
  return {angle,rest,pin,tilt:Math.asin(lean/m.rod),travel:pin[1]+rise-(y+m.rod)}
}

export function pose(plan,state,{result,rigs,anchor,contact,box,access,spaces}) {
  const {kind,measures:m,size}=plan
  if (!rigs.fixed) rigs.fixed=identity
  const space=(id,center,extent,rig='fixed')=>box(id,center,extent,rig,spaces)

  if (kind==='rotarySprinkler') {
    const p=m.pivot, angle=state.spin*tau
    rigs.rotor=hinge(Y,angle,p)
    tripod(m.padRadius,Math.PI/2).forEach(([x,z],i)=>contact('pad.'+i,[x,0,z],'fixed',.022))
    contact('hose',[0,0,m.inlet[2]-m.stub+.012],'fixed',.012)
    anchor('inlet','inlet',[0,.0125,m.inlet[2]-m.stub],'fixed',[0,0,-1])
    anchor('bearing','joint',p,'fixed',Y,Z)
    anchor('carry','hand',[0,p[1]-.07,0],'fixed',Y,Z)
    for (let i=0;i<m.arms;i++) {
      const a=i*tau/m.arms, c=Math.cos(a), s=Math.sin(a)
      // Each elbow throws its jet backwards and slightly upwards. The reaction
      // turns the rotor about +Y, 30 mm of nozzle beyond the elbow.
      const aim=unit([-s*.82,.36,c*.82])
      anchor('jet.'+i,'outlet',add([m.arm*c,p[1]+.008,m.arm*s],mul(aim,.03)),'rotor',aim,Y)
    }
    box('stand',[0,p[1]*.5-.01,0],[.33,p[1]-.02,.31])
    box('rotor',[0,p[1]+.014,0],[m.arm*2+.02,.04,m.arm*2+.02],'rotor')
    box('hose',[0,.04,m.inlet[2]-m.stub*.5],[.04,.08,m.stub])
    space('sweep',[0,p[1]+.014,0],[m.arm*2+.08,.08,m.arm*2+.08])
    access(.5,.5)
    result.rotorAngle=angle
  } else if (kind==='impactSprinkler') {
    const p=m.pivot, turn=(state.sweep-.5)*m.sector, swing=state.beat*m.armTravel
    // The nozzle barrel leaves the chamber 30 mm above the bearing shoulder.
    const aim=[0,Math.sin(m.pitch),-Math.cos(m.pitch)], body=add(p,[0,.03,0])
    rigs.head=hinge(Y,turn,p)
    rigs.arm=compose(rigs.head,hinge(Y,swing,p))
    tripod(m.footRadius,Math.PI/2).forEach(([x,z],i)=>contact('foot.'+i,[x,0,z],'fixed',.03))
    anchor('inlet','inlet',m.inlet,'fixed',[0,0,-1])
    anchor('carry','hand',[0,(m.hub[1]+p[1])*.5,0],'fixed',Y,Z)
    anchor('bearing','joint',p,'fixed',Y,Z)
    anchor('nozzle','outlet',add(body,mul(aim,m.reach)),'head',aim,Y)
    anchor('spoon','joint',add(body,mul(aim,m.reach+.02)),'arm',aim,Y)
    box('tripod',[0,m.hub[1]*.5,.075],[.6,m.hub[1],.53])
    box('riser',[0,(m.hub[1]+p[1])*.5,0],[.05,p[1]-m.hub[1],.05])
    // Head from the trip lever to the bridge boss, arm from the spoon to the weight.
    box('head',[0,p[1]+.049,-.026],[.056,.144,.118],'head')
    box('arm',[.003,p[1]+.08,-.008],[.04,.03,.21],'arm')
    space('sweep',[0,p[1]+.05,0],[.3,.16,.3])
    access(.6,.7)
    result.headAngle=turn
    result.armAngle=swing
  } else if (kind==='fanSprinkler') {
    const p=m.pivot, angle=(state.rock-.5)*2*m.swing, [rx,rz]=m.runner
    rigs.bar=hinge(Z,angle,p)
    for (const s of signs) for (const f of signs) contact('pad.'+s+'.'+f,[s*rx,0,f*(rz-.04)],'fixed',.014)
    anchor('inlet','inlet',m.inlet,'fixed',[0,0,-1])
    anchor('carry','hand',[0,p[1]+.022,rz-.02],'fixed',X,Y)
    anchor('axis','joint',p,'fixed',Z,Y)
    for (const [id,k] of [['back',-1],['centre',0],['front',1]]) {
      // End and centre nipples of the arched tube, 12.5 mm proud of its centre line.
      const u=k*.88, lean=u*.42, out=[0,Math.cos(lean),Math.sin(lean)]
      anchor('jet.'+id,'outlet',add([0,p[1]+m.arch*(1-u*u),u*m.bar*.5],mul(out,.0125)),'bar',out,X)
    }
    box('sled',[0,.045,-.035],[2*rx+.03,.09,.5])
    box('bar',[0,p[1]+m.arch*.5,0],[.03,m.arch+.03,m.bar],'bar')
    space('fan',[0,.4,0],[1,.66,m.bar+.1])
    access(.5,.5)
    result.barAngle=angle
  } else if (kind==='brassNozzle') {
    const c=m.axisY, open=state.twist*m.travel, angle=state.twist*m.turns*tau
    rigs.barrel=hinge(Z,angle,[0,c,0],[0,c,open])
    contact('nut',[0,0,m.inlet+.01],'fixed',.008)
    // The knurled ring turns on the ground. Its lowest point only travels with the thread.
    contact('barrel',[0,0,.008+open],'fixed',.008)
    anchor('inlet','inlet',[0,c,m.inlet],'fixed',[0,0,-1])
    anchor('outlet','outlet',[0,c,m.tip],'barrel',Z,Y)
    anchor('stem','hand',[0,c,-.014],'fixed',Z,Y)
    anchor('barrel','hand',[0,c,.008],'barrel',Z,Y)
    box('stem',[0,c,(m.inlet-.004)*.5],[.038,.038,-m.inlet-.004])
    // A round barrel sweeps no more than its own envelope, so the box only slides.
    box('barrel',[0,c,(m.tip-.004)*.5+open],[.038,.038,m.tip+.004])
    space('jet',[0,c+.06,m.tip+.3],[.3,.3,.6])
    access(.4,.4)
    result.opening=open
    result.barrelAngle=angle
  } else if (kind==='hoseGun') {
    const c=m.axisY, angle=state.squeeze*m.throw, pull=m.arm*Math.sin(angle)
    rigs.trigger=hinge(Y,-angle,m.pin)
    rigs.stem=slide([0,0,-pull])
    contact('barrel',[0,0,.03],'fixed',.01)
    contact('grip',[.07,0,-.004],'fixed',.014)
    contact('inlet',[m.butt[0]+.012,0,m.butt[2]],'fixed',.01)
    anchor('grip','hand',[.066,c,-.004],'fixed',X,Z)
    anchor('trigger','hand',[.07,c,-.058],'trigger',Z,[-1,0,0])
    anchor('pin','joint',m.pin,'fixed',Y,Z)
    anchor('inlet','inlet',add(m.butt,[.034,0,0]),'fixed',X,Y)
    anchor('outlet','outlet',[0,c,m.muzzle],'fixed',Z,Y)
    box('barrel',[0,c,.031],[.03,.028,.13])
    box('grip',[.076,.013,-.006],[.15,.026,.044])
    box('trigger',[.062,c,-.054],[.1,.012,.022],'trigger')
    box('stem',[0,c,-.039],[.012,.012,.022],'stem')
    space('squeeze',[.062,c,-.038],[.12,.05,.06])
    space('jet',[0,c+.06,m.muzzle+.3],[.3,.3,.6])
    access(.4,.4)
    result.triggerAngle=angle
    result.valveTravel=pull
  } else if (kind==='hoseSplitter') {
    const c=m.axisY
    for (const [name,s] of [['left',-1],['right',1]]) {
      const d=[s*Math.sin(m.branch),0,Math.cos(m.branch)], stem=[d[0]*m.valve,0,d[2]*m.valve]
      const rig=s<0?'tapLeft':'tapRight', turn=s*(1-state[name])*Math.PI/2
      rigs[rig]=hinge(Y,turn,stem)
      contact('valve.'+name,stem,'fixed',.012)
      anchor('outlet.'+name,'outlet',[d[0]*m.outlet,c,d[2]*m.outlet],'fixed',d,Y)
      anchor('tap.'+name,'hand',[stem[0]+d[0]*m.lever*.7,.052,stem[2]+d[2]*m.lever*.7],rig,d,Y)
      anchor('stem.'+name,'joint',[stem[0],.046,stem[2]],'fixed',Y,d)
      // The lever box is yawed onto its branch before the tap turns it.
      const along=s<0?'leverLeft':'leverRight'
      rigs[along]=compose(rigs[rig],hinge(Y,s*m.branch,stem))
      box('lever.'+name,[stem[0],.051,stem[2]+m.lever*.45],[.014,.008,m.lever+.012],along)
    }
    contact('nut',[0,0,m.inlet+.01],'fixed',.008)
    anchor('inlet','inlet',[0,c,m.inlet],'fixed',[0,0,-1])
    box('body',[0,.023,(m.inlet+m.outlet*Math.cos(m.branch))*.5],[.098,.046,m.outlet*Math.cos(m.branch)-m.inlet])
    space('turn',[0,.06,.036],[.16,.05,.12])
    access(.4,.4)
    result.leftOpen=state.left
    result.rightOpen=state.right
  } else if (kind==='tapKey') {
    const c=m.axisY, back=-m.shaft*.5, front=m.shaft*.5
    for (const s of signs) {
      contact('grip.'+s,[s*m.handle*.3,0,back],'fixed',.01)
      anchor('grip.'+s,'hand',[s*m.handle*.3,c,back],'fixed',[s,0,0],Y)
    }
    contact('bell',[0,0,front-.012],'fixed',.008)
    anchor('socket','drive',[0,c,front],'fixed',Z,Y)
    anchor('thong','mount',[0,.004,back-.06],'fixed',Y,Z)
    box('handle',[0,c,back],[m.handle,.028,.028])
    box('shaft',[0,c,0],[.028,.028,m.shaft])
    box('thong',[0,.004,back-.036],[.03,.008,.06])
    space('turn',[0,c,back],[m.handle+.04,m.handle+.04,.06])
    space('engage',[0,c,front+m.depth*.5],[.03,.03,m.depth])
    access(.4,.4)
    result.socketDepth=m.depth
  } else if (kind==='wateringLance') {
    const c=m.axisY, v=m.valve, turn=-(1-state.lever)*Math.PI/2
    const aim=[Math.sin(m.neck),0,Math.cos(m.neck)], rose=m.rose
    // The lever lies along the tube when open and across it when shut.
    rigs.lever=hinge(Y,turn,v)
    contact('valve',[v[0],0,v[2]],'fixed',.012)
    contact('guard',[0,0,v[2]+.035],'fixed',.006)
    contact('rose',[rose[0],0,rose[2]],'fixed',.006)
    anchor('grip','hand',[0,c,(m.grip[0]+m.grip[1])*.5],'fixed',Z,Y)
    anchor('lever','hand',[0,.056,v[2]-.055],'lever',[0,0,-1],Y)
    anchor('stem','joint',[v[0],.05,v[2]],'fixed',Y,Z)
    anchor('inlet','inlet',[0,c,m.inlet],'fixed',[0,0,-1])
    anchor('rose','outlet',add(rose,mul(aim,.003)),'fixed',aim,Y)
    box('handle',[0,c,(m.inlet+v[2]-.02)*.5],[.04,.04,v[2]-.02-m.inlet])
    box('valve',[0,.025,v[2]],[.036,.05,.04])
    box('lever',[0,.055,v[2]-.036],[.014,.008,.076],'lever')
    box('tube',[0,c,(v[2]+.4)*.5],[.014,.014,.36-v[2]])
    box('rose',[rose[0]*.6,c,rose[2]-.03],[.11,2*m.roseRadius,.11])
    space('turn',[0,.058,v[2]],[.17,.03,.17])
    space('shower',add(rose,mul(aim,.26)),[.46,.3,.46])
    access(.5,.6)
    result.opening=state.lever
  } else if (kind==='hoseCoupling') {
    const c=m.axisY, gap=state.screw*m.travel, angle=state.screw*m.turns*tau
    // The swivel nut carries the flanged tail along the male thread.
    rigs.tail=slide([0,0,gap])
    rigs.nut=hinge(Z,angle,[0,c,0],[0,c,gap])
    // The turning nut keeps its lowest point, which slides with the tail.
    contact('nut',[0,0,-.002],'tail',.008)
    contact('hose.back',[0,0,-m.stub+.02],'fixed',.012)
    contact('hose.front',[0,0,m.stub-.02],'tail',.012)
    anchor('hose.back','inlet',[0,.0125,-m.stub],'fixed',[0,0,-1])
    anchor('hose.front','outlet',[0,.0125,m.stub],'tail',Z,Y)
    anchor('nut','hand',[0,c,-.002],'nut',Z,Y)
    anchor('seat','joint',[0,c,0],'fixed',Z,Y)
    box('male',[0,.02,(-m.stub-.022)*.5],[.036,.04,m.stub-.022])
    box('nut',[0,c,-.0015],[.042,.042,.019],'tail')
    box('tail',[0,.02,(m.stub+.008)*.5],[.03,.04,m.stub-.008],'tail')
    space('part',[0,c,m.stub+m.travel*.5],[.05,.05,m.travel])
    space('grasp',[0,c,0],[.12,.12,.08])
    access(.4,.4)
    result.gap=gap
    result.nutAngle=angle
  } else if (kind==='footValve') {
    const r=m.base, pin=m.pin, angle=-state.lever*m.throw, lift=state.lever*m.lift
    const droop=m.throw*.5, fall=[0,-Math.sin(droop),Math.cos(droop)], side=add(pin,[.014,0,0])
    // A pull on the cord raises the lever, whose shaft lifts the disc off its seat.
    rigs.lever=hinge(X,angle,pin)
    rigs.poppet=slide([0,lift,0])
    for (const s of signs) {
      contact('base.x.'+s,[s*(r-.004),0,0],'fixed',.006)
      contact('base.z.'+s,[0,0,s*(r-.004)],'fixed',.006)
    }
    anchor('suction','outlet',[0,m.tail,0],'fixed',Y,Z)
    anchor('intake','inlet',[0,.004,0],'fixed',[0,-1,0],Z)
    anchor('cord','mount',add(side,mul(fall,m.arm)),'lever',Y,Z)
    anchor('lever','hand',add(side,mul(fall,m.arm*.7)),'lever',fall,Y)
    anchor('shaft','joint',pin,'fixed',X,Y)
    anchor('disc','joint',[0,m.seat,0],'poppet',Y,Z)
    box('strainer',[0,m.seat*.5,0],[2*r,m.seat,2*r])
    box('body',[0,(m.seat+m.tail)*.5,0],[.094,m.tail-m.seat,.094])
    box('lever',add(side,mul(fall,m.arm*.5)),[.008,m.arm*Math.sin(droop)+.02,m.arm*Math.cos(droop)+.02],'lever')
    space('pull',[.014,pin[1]+.14,pin[2]+m.arm*.9],[.08,.3,.1])
    access(.4,.4)
    result.leverAngle=angle
    result.lift=lift
  } else if (kind==='wellBucket') {
    const p=m.pivot, R=m.bailRadius, angle=(1-state.bail)*m.rest
    // The bail falls forward past the rim until its wire meets the staves.
    rigs.bail=hinge(X,angle,p)
    for (const s of signs) {
      contact('chime.x.'+s,[s*(m.radius-.008),0,0])
      contact('chime.z.'+s,[0,0,s*(m.radius-.008)])
      anchor('pivot.'+s,'joint',[s*(m.topRadius-.008),p[1],0],'fixed',[s,0,0],Y)
      box('ear.'+s,[s*(m.topRadius-.008),(m.lip+p[1]+.022)*.5,0],[.018,p[1]+.022-m.lip,.05])
    }
    anchor('grip','hand',[0,p[1]+R,0],'bail',X,Y)
    anchor('hook','mount',[0,p[1]+R+.034,0],'bail',Y,Z)
    anchor('mouth','fill',[0,m.lip,0],'fixed',Y,Z)
    box('pail',[0,m.lip*.5,0],[2*m.topRadius,m.lip,2*m.topRadius])
    box('bail',[0,p[1]+(R+.04)*.5,0],[2*R+.012,R+.04,.014],'bail')
    space('swing',[0,p[1]+(R-.025)*.5,R*.5+.015],[2*R+.05,R+.115,R+.07])
    access(.5,.5)
    result.bailAngle=angle
    result.resting=state.bail===0
  } else if (kind==='fieldSprayer') {
    const k=linkage(m,state.pump), [a,b]=m.tank, g=m.grip, l=m.lance, px=m.pivot[0]
    rigs.lever=hinge(X,k.angle,m.pivot)
    rigs.link=hinge(X,k.tilt,k.rest,k.pin)
    rigs.plunger=slide([0,k.travel,0])
    // The skirt bears on the four shoulders of its rounded section.
    const q=.5**(1/m.section)
    for (const s of signs) for (const f of signs) contact('skirt.'+s+'.'+f,[s*(a-.004)*q,0,f*(b-.004)*q],'fixed',.012)
    anchor('lever','hand',g,'lever',[.03,.14,.2],Y)
    anchor('pivot','joint',m.pivot,'fixed',X,Y)
    anchor('crank','joint',k.rest,'lever',X,Y)
    anchor('crosshead','joint',add(k.rest,[0,m.rod,0]),'plunger',X,Y)
    for (const s of signs) anchor('strap.'+s,'mount',[s*.085,.3,b+.042],'fixed',Z,Y)
    anchor('lance','hand',add(l,[0,.07,0]),'fixed',Y,Z)
    anchor('nozzle','outlet',[l[0]-.027,l[1]+.542,0],'fixed',[-.6,.8,0],Y)
    anchor('fill','fill',[-.04,m.top+.03,0],'fixed',Y,Z)
    box('tank',[0,m.top*.5,0],[2*a,m.top,2*b])
    box('lid',[-.04,m.top+.027,0],[.11,.056,.11])
    box('pump',[px,.37,k.rest[2]],[.04,.29,.04])
    box('lance',[l[0]-.01,l[1]+.27,0],[.06,.56,.04])
    box('harness',[0,.28,b+.022],[.26,.42,.045])
    // The lever box lies along the line from the crank pin through the pivot to the grip.
    const rise=g[1]-m.pivot[1], run=g[2]-m.pivot[2], span=Math.hypot(rise,run)+.06
    rigs.leverArm=compose(rigs.lever,hinge(X,-Math.atan2(rise,run),m.pivot))
    box('lever',[px+.015,m.pivot[1],m.pivot[2]+(span-m.crank)*.5],[.07,.08,span+m.crank],'leverArm')
    box('link',add(k.rest,[.011,m.rod*.5,0]),[.006,m.rod+.016,.016],'link')
    box('plunger',add(k.rest,[0,m.rod+.085,0]),[.014,.17,.014],'plunger')
    space('stroke',[px+.018,.2,.24],[.1,.44,.52])
    space('carry',[0,.3,b+.2],[.5,.6,.3])
    access(.6,.6)
    result.leverAngle=k.angle
    result.plunger=k.travel
  } else if (kind==='compressionSprayer') {
    const r=m.radius, lift=state.pump*m.stroke, l=m.lance
    rigs.plunger=slide([0,lift,0])
    for (const s of signs) {
      contact('foot.x.'+s,[s*(r-.004),0,0])
      contact('foot.z.'+s,[0,0,s*(r-.004)])
    }
    anchor('pump','hand',[0,m.handleY,0],'plunger',X,Y)
    anchor('rod','joint',[0,m.top+.04,0],'plunger',Y,Z)
    anchor('fill','fill',[0,m.top+.03,0],'fixed',Y,Z)
    anchor('lance','hand',add(l,[0,.06,0]),'fixed',Y,Z)
    anchor('nozzle','outlet',[l[0]-.027,l[1]+.517,0],'fixed',[-.6,.8,0],Y)
    anchor('strap','mount',[r+.036,.2,0],'fixed',X,Y)
    box('tank',[0,m.top*.5,0],[2*r,m.top,2*r])
    box('head',[0,m.top+.022,0],[.07,.05,.1])
    box('handle',[0,m.handleY,0],[.13,.034,.034],'plunger')
    box('rod',[0,(m.top+.04+m.handleY)*.5,0],[.01,m.handleY-m.top-.04,.01],'plunger')
    box('lance',[l[0]-.01,l[1]+.255,0],[.06,.54,.04])
    box('strap',[r+.02,.2,0],[.045,.31,.04])
    space('stroke',[0,m.handleY+m.stroke*.5,0],[.2,m.stroke+.08,.12])
    access(.5,.5)
    result.plunger=lift
  } else if (kind==='dripCan') {
    const r=m.radius, ck=m.cock, turn=state.valve*Math.PI/2
    // The key lies across the bore when shut and in line with it when open.
    rigs.key=hinge(Y,turn,ck)
    tripod(m.standRadius,-Math.PI/2).forEach(([x,z],i)=>contact('pad.'+i,[x,0,z],'fixed',.02))
    anchor('drip','outlet',m.tip,'fixed',[0,-1,0],Z)
    anchor('key','hand',[ck[0],ck[1]+.034,ck[2]],'key',X,Y)
    anchor('plug','joint',ck,'fixed',Y,Z)
    anchor('mouth','fill',[0,m.lip,0],'fixed',Y,Z)
    anchor('handle','hand',[0,.25,-r-.035],'fixed',Y,[0,0,-1])
    box('vessel',[0,(m.lip+m.base-.008)*.5,0],[2*r+.004,m.lip-m.base+.008,2*r+.004])
    box('stand',[0,(m.base-.008)*.5,0],[.29,m.base-.008,.27])
    box('cock',[0,.115,ck[2]+.014],[.04,.1,.075])
    box('key',[ck[0],ck[1]+.034,ck[2]],[.044,.014,.008],'key')
    box('handle',[0,.25,-r-.02],[.03,.13,.04])
    space('drip',[m.tip[0],m.tip[1]*.5,m.tip[2]],[.1,m.tip[1],.1])
    space('turn',[ck[0],ck[1]+.034,ck[2]],[.06,.03,.06])
    access(.5,.5)
    result.flow=Math.sin(turn)**2
  } else {
    throw new RangeError('Unknown irrigation object '+kind)
  }
  return result
}
