import { X,Y,Z, sub,mul,cross,unit, hinge,compose,point } from '../math.js'

// Vineyard pruning kit, Südliche Weinstraße around 1980. Every tool is
// authored lying flat (X across, Z along, grip towards +Z). It either lies
// on a flat face or is laid onto the ground through three real support
// points that enclose its centre of mass. Offsets along Z are measured from
// the pivot, ferrule or eye. Angles are radians, lengths metres.
export const specs={
  secateurs:{family:'garden',size:[.088,.017,.214],state:{open:.5},measures:{
    pivot:[0,0,-.037],plane:.008,jaw:.52,reach:.068,tail:.14,grip:[.0191,.094],
    seat:[.0089,.038],band:.0136,latch:[-.006,.135]}},
  hedgeShears:{family:'garden',size:[.25,.036,.52],state:{open:.5},measures:{
    pivot:[0,0,-.019],plane:.016,jaw:.96,reach:.245,blade:.003,tip:[.003,-.245],
    grip:[.0371,.17],handle:[.105,.29],bolt:[.0066,.025]}},
  loppers:{family:'garden',size:[.305,.035,.675],state:{open:.5},measures:{
    pivot:[0,0,-.235],plane:.017,jaw:.7,reach:.1,grip:[.0328,.5],handle:[.12,.58],
    bolt:[.003,.028],nut:.00875}},
  grassShears:{family:'garden',size:[.072,.104,.34],state:{open:.5},measures:{
    pivot:[0,0,-.0425],hinge:[0,.04,-.0464],finger:.03,drive:.016,swing:.263,
    reach:.125,blade:.003,heel:[.02,.075],grip:[.03,.062]}},
  pruningSaw:{family:'garden',size:[.072,.03,.485],measures:{
    front:[.0055,0,.092],thick:.024,blade:.0012,length:.33,
    heelA:[-.0185,0,.092],heelB:[.031,0,.092],tip:[-.0205,.0114,-.238]}},
  foldingSaw:{family:'garden',size:[.187,.034,.205],state:{open:.5},measures:{
    pivot:[.073,0,-.0815],cheek:.009,slot:.003,blade:.001,reach:.165,butt:.182,wing:.033}},
  billhook:{family:'garden',size:[.095,.0375,.375],measures:{
    ferrule:[.0195,0,.0505],plane:.017,blade:.004,grip:.135,
    crownA:[.0255,.015,-.1765],crownB:[-.0065,.015,-.1855],belly:[.0195,0,.1205]}},
  graftingKnife:{family:'garden',size:[.077,.0125,.112],state:{open:.5},measures:{
    pivot:[.0265,0,-.0455],scale:.0038,liner:.0008,gap:.003,blade:.0022,reach:.064,
    bolster:[-.0085,.0085,-.006],buttA:[-.011,.088],buttB:[.011,.09],tip:[-.0066,-.064],
    hilt:[0,.0455],hiltSize:[.023,.111],edge:[.0004,-.0293],edgeSize:[.0147,.0705]}},
  buddingKnife:{family:'garden',size:[.07,.0125,.124],state:{open:.5},measures:{
    pivot:[.0241,0,-.052],scale:.0038,liner:.0008,gap:.003,blade:.0022,reach:.058,
    bolster:[-.0075,.0075,-.006],buttA:[-.009,.08],buttB:[.009,.08],tip:[.003,-.058],
    hilt:[-.0002,.052],hiltSize:[.021,.123],edge:[.0004,-.0263],edgeSize:[.0138,.0645]}},
  pruningKnife:{family:'garden',size:[.089,.0137,.133],state:{open:.5},measures:{
    pivot:[.0292,0,-.0548],scale:.0042,liner:.0008,gap:.0034,blade:.0026,reach:.0725,
    bolster:[-.009,.0095,-.007],buttA:[-.0165,.105],buttB:[.0142,.08],tip:[-.0108,-.0725],
    hilt:[-.00115,.05475],hiltSize:[.0317,.1315],edge:[-.00135,-.0335],edgeSize:[.0199,.079]}},
  axe:{family:'garden',size:[.188,.035,.765],measures:{
    eye:[.046,0,-.3255],plane:.017,cheekA:[.066,0,-.2955],cheekB:[.006,0,-.2925],knob:[.024,.002,.3695],
    headAt:[0,.017,-.3195],headSize:[.185,.034,.121],haftAt:[.0368,.017,.0115],haftSize:[.0735,.031,.737],
    grip:[.038,.017,.2745],bit:[-.092,.017,-.3195]}},
  hatchet:{family:'garden',size:[.15,.029,.392],measures:{
    eye:[.037,0,-.1635],plane:.014,cheekA:[.053,0,-.1395],cheekB:[.003,0,-.1365],knob:[.021,0,.1865],
    toeA:[.053,0,-.1875],toeB:[.003,0,-.1875],
    headAt:[0,.014,-.1355],headSize:[.147,.028,.117],haftAt:[.0275,.014,.002],haftSize:[.055,.028,.384],
    grip:[.029,.014,.1265],bit:[-.0715,.014,-.1355]}},
  splittingMaul:{family:'garden',size:[.186,.058,.875],measures:{
    eye:[.033,0,-.398],plane:.028,cheekA:[.057,0,-.37],cheekB:[.003,0,-.37],knob:[.033,.011,.422],
    headAt:[0,.028,-.398],headSize:[.183,.056,.073],haftAt:[.033,.028,.003],haftSize:[.042,.035,.863],
    grip:[.033,.028,.302],bit:[-.091,.028,-.398]}}
}

const smooth=(a,b,x)=>{
  const t=Math.max(0,Math.min(1,(x-a)/(b-a)))
  return t*t*(3-2*t)
}
const about=(angle,p)=>hinge(Y,angle,p,p)
const slide=p=>({x:[...X],y:[...Y],z:[...Z],origin:p})

// Rigid frame that lays three support points, given in tool coordinates,
// onto the ground plane. The first point keeps its plan position.
function settle(a,b,c) {
  let n=cross(sub(b,a),sub(c,a))
  if (n[1]<0) n=mul(n,-1)
  n=unit(n)
  const k=cross(n,Y),s=Math.hypot(...k)
  return hinge(s<1e-9?X:unit(k),Math.atan2(s,n[1]),a,[a[0],0,a[2]])
}

// Appends frames, supports, anchors, collision and clearances for the kit.
// The dispatcher owns state validation and the shared result arrays.
export function pose(plan,state,{result,rigs,anchor,contact,box,access,spaces}) {
  const {kind,measures:m,size}=plan
  const ground=(id,p,radius=.006)=>{
    const w=point(rigs.rest,p)
    contact(id,[w[0],0,w[2]],'fixed',radius)
  }
  const z=d=>m.pivot[2]+d

  if (kind==='secateurs') {
    const P=m.pivot,c=m.plane,half=state.open*m.jaw/2
    rigs.blade=about(half,P)
    rigs.hook=about(-half,P)
    // Three volute coils telescope between the two spring seats.
    const S=point(rigs.blade,[m.seat[0],0,z(m.seat[1])]),step=S[0]-m.band/2
    for (let k=0;k<3;k++) rigs['spring.'+k]=slide([S[0]-k*step,0,S[2]])
    // The catch swings clear of its pin at the very start of the stroke.
    const L=[m.latch[0],0,z(m.latch[1])]
    rigs.catch=compose(rigs.hook,about(smooth(0,.06,state.open)*Math.PI/2,L))
    for (const [s,rig] of [[1,'blade'],[-1,'hook']]) {
      contact('grip.'+rig,[s*m.grip[0],0,z(m.grip[1])],rig,.008)
      anchor('grip.'+rig,'hand',[s*m.grip[0],c,z(m.grip[1])],rig,[0,0,-1],Y)
      box('handle.'+rig,[s*.01325,c,z(.0753)],[.032,.016,.141],rig)
    }
    contact('nut',P,'hook',.005)
    anchor('pivot','joint',[0,c,P[2]],'hook',Y,Z)
    anchor('jaw','edge',[0,c,z(-.03)],'fixed',[0,0,-1],Y)
    anchor('catch','hand',[L[0]+.0148,c+.005,L[2]],'catch',Y,Z)
    box('blade',[-.003,c+.002,z(-.028)],[.0235,.0045,.081],'blade')
    box('hook',[.0065,c-.002,z(-.0245)],[.024,.0045,.0745],'hook')
    box('bolt',[0,.00775,P[2]],[.0155,.0155,.0155],'hook')
    for (let k=0;k<3;k++) box('spring.'+k,[-m.band/2,c,0],[m.band,.0122,.0122],'spring.'+k)
    box('catch',[L[0]+.0069,c+.005,L[2]],[.0202,.0024,.0064],'catch')
    box('sweep',[0,c,0],[.12,.02,size[2]],'fixed',spaces)
    access(.4,.4)
    result.jawAngle=2*half
  } else if (kind==='hedgeShears'||kind==='loppers') {
    const P=m.pivot,c=m.plane,half=state.open*m.jaw/2,long=kind==='loppers'
    const A=about(half,P),B=about(-half,P),[gx,gd]=m.grip
    const names=long?['blade','hook']:['upper','lower']
    const ga=point(A,[gx,0,z(gd)]),gb=point(B,[-gx,0,z(gd)])
    // Loppers settle on the pivot nut, hedge shears on the lower blade tip.
    const third=long?[0,m.bolt[0],z(-m.nut)]:point(B,[m.tip[0],c-m.blade,z(m.tip[1])])
    rigs.rest=settle(gb,ga,third)
    rigs[names[0]]=compose(rigs.rest,A)
    rigs[names[1]]=compose(rigs.rest,B)
    ground('grip.'+names[0],ga,.012)
    ground('grip.'+names[1],gb,.012)
    ground(long?'nut':'tip',third,.005)
    const hold=m.handle[1]-.07
    for (const [s,rig] of [[1,names[0]],[-1,names[1]]]) {
      anchor('grip.'+rig,'hand',[s*(gx+.002),c,z(hold)],rig,[0,0,-1],Y)
      if (long) box('handle.'+rig,[s*.023,c,z(.296)],[.057,.034,.569],rig)
      else box('handle.'+rig,[s*.026,c,z(.15)],[.063,.032,.281],rig)
    }
    anchor('pivot','joint',[0,c,P[2]],'rest',Y,Z)
    if (long) {
      anchor('jaw','edge',[0,c,z(-.045)],'rest',[0,0,-1],Y)
      box('blade',[-.0045,c+.003,z(-.035)],[.036,.007,.131],'blade')
      box('hook',[.01,c-.003,z(-.031)],[.037,.007,.123],'hook')
      box('bolt',[0,.0155,P[2]],[.023,.025,.023],'rest')
      box('sweep',[0,.02,0],[.5,.04,size[2]],'fixed',spaces)
    } else {
      anchor('jaw','edge',[0,c,z(-.12)],'rest',[0,0,-1],Y)
      box('blade.upper',[-.0105,c+.0015,z(-.1125)],[.034,.004,.266],'upper')
      box('blade.lower',[.0105,c-.0015,z(-.1125)],[.034,.004,.266],'lower')
      box('bolt',[0,.0158,P[2]],[.019,.0184,.019],'rest')
      box('sweep',[0,.02,0],[.37,.04,size[2]],'fixed',spaces)
    }
    access(.5,.5)
    result.jawAngle=2*half
  } else if (kind==='grassShears') {
    const P=m.pivot,Q=m.hinge,lift=-m.swing*state.open
    // A pin below the lever hinge travels fore and aft in the radial slot of
    // the blade tail and turns the upper blade around its bolt. The pin leans
    // with the lever; it is followed where it crosses the middle of the tail.
    const closed=Math.atan2(Q[2]-P[2],m.drive)
    const slot=Math.atan2(Q[2]-(Q[1]-1.5*m.blade)*Math.tan(lift)-P[2],m.drive)
    rigs.blade=about(closed-slot,P)
    rigs.lever=hinge(X,lift,Q,Q)
    contact('tip',[-.001,0,z(-m.reach)],'fixed',.004)
    for (const s of [-1,1]) contact('heel.'+s,[s*m.heel[0],0,z(m.heel[1])],'fixed',.006)
    anchor('grip.lower','hand',[0,m.grip[0],z(.155)],'fixed',[0,0,-1],Y)
    anchor('grip.upper','hand',[0,m.grip[1],Q[2]+.155],'lever',[0,0,-1],Y)
    anchor('pivot','joint',[0,m.blade,P[2]],'fixed',Y,Z)
    anchor('hinge','joint',Q,'fixed',X,Y)
    anchor('jaw','edge',[0,m.blade,z(-.07)],'fixed',[0,0,-1],Y)
    box('blade.lower',[-.008,.0015,z(-.0565)],[.029,.0035,.138])
    box('base',[0,.0285,z(.03)],[.067,.057,.09])
    box('handle.lower',[0,.0265,z(.13)],[.027,.047,.161])
    box('blade.upper',[.0095,.0045,z(-.0565)],[.032,.0035,.138],'blade')
    box('lever',[.004,.0387,Q[2]+.1045],[.042,.0707,.222],'lever')
    box('squeeze',[0,.085,z(.11)],[.05,.09,.23],'fixed',spaces)
    access(.45,.4)
    result.jawAngle=slot-closed
    result.leverAngle=lift
  } else if (kind==='pruningSaw') {
    rigs.rest=settle(m.heelA,m.heelB,m.tip)
    ground('heel.-1',m.heelA)
    ground('heel.1',m.heelB)
    ground('tip',m.tip,.004)
    const [fx,,fz]=m.front,c=m.thick/2
    anchor('grip','hand',[fx-.003,c,fz+.09],'rest',[0,0,-1],Y)
    anchor('hang','mount',[fx-.018,c,fz-.307],'rest',Y,Z)
    anchor('teeth','edge',[fx-.0242,c,fz-.165],'rest',[-1,0,0],Y)
    box('handle',[fx-.0035,c,fz+.073],[.065,.025,.15],'rest')
    box('blade',[fx-.00675,c,fz-.1275],[.0675,.002,.406],'rest')
    access(.5,.5)
  } else if (kind==='foldingSaw') {
    const P=m.pivot,turn=(1-state.open)*Math.PI,c=m.cheek+m.slot/2,high=2*m.cheek+m.slot
    // The screw head is countersunk, so the lower cheek lies flat. The
    // corners of its face bound the patch that carries the open blade.
    rigs.blade=about(turn,P)
    const face=[[-.018,-.008],[.014,-.012],[.019,.08],[.014,.172],[-.016,.168],[-.0215,.13],[-.021,.03]]
    face.forEach(([x,d],i)=>contact('cheek.'+i,[P[0]+x,0,z(d)],'fixed',.006))
    anchor('grip','hand',[P[0],c,z(.09)],'fixed',[0,0,-1],Y)
    anchor('pivot','joint',[P[0],c,P[2]],'fixed',Y,Z)
    anchor('lock','hand',[P[0],m.wing,P[2]],'fixed',Y,Z)
    anchor('tip','edge',[P[0]+.004,c,z(-m.reach)],'blade',[0,0,-1],Y)
    box('handle',[P[0]-.001,high/2,z(.0815)],[.044,high,.205])
    box('bolt',[P[0],(high+m.wing)/2,P[2]],[.026,m.wing-high,.016])
    box('blade',[P[0]+.0025,c,z(-.076)],[.0215,.0016,.179],'blade')
    box('blade.heel',[P[0]+.0005,c,z(-.002)],[.026,.0016,.031],'blade')
    box('swing',[P[0]-.073,c,P[2]],[.186,.02,.332],'fixed',spaces)
    access(.45,.45)
    result.bladeAngle=turn
  } else if (kind==='billhook') {
    // The thick handle and the far edge of the hook's crown carry it; the
    // weight of the blade falls between those two crown points.
    rigs.rest=settle(m.crownA,m.crownB,m.belly)
    ground('crown.back',m.crownA,.004)
    ground('crown.front',m.crownB,.004)
    ground('belly',m.belly,.01)
    const [fx,,fz]=m.ferrule,c=m.plane
    anchor('grip','hand',[fx,c,fz+.08],'rest',[0,0,-1],Y)
    anchor('edge','edge',[fx-.031,c,fz-.12],'rest',[-1,0,0],Y)
    anchor('beak','edge',[fx-.066,c,fz-.21],'rest',[-1,0,0],Y)
    box('blade',[fx-.0195,c,fz-.118],[.094,.0045,.237],'rest')
    box('handle',[fx,c,fz+.068],[.035,.034,.141],'rest')
    access(.45,.45)
  } else if (kind.endsWith('Knife')) {
    const P=m.pivot,turn=(1-state.open)*Math.PI,high=2*(m.scale+m.liner)+m.gap,c=high/2
    // The handle lies on its lower scale; the corners of that face bound
    // the patch, which also carries the blade when it stands out sideways.
    rigs.blade=about(turn,P)
    contact('bolster.-1',[P[0]+m.bolster[0],0,z(m.bolster[2])],'fixed',.004)
    contact('bolster.1',[P[0]+m.bolster[1],0,z(m.bolster[2])],'fixed',.004)
    contact('butt.-1',[P[0]+m.buttA[0],0,z(m.buttA[1])],'fixed',.004)
    contact('butt.1',[P[0]+m.buttB[0],0,z(m.buttB[1])],'fixed',.004)
    anchor('grip','hand',[P[0]+m.hilt[0],c,z(m.hilt[1])],'fixed',[0,0,-1],Y)
    anchor('pivot','joint',[P[0],c,P[2]],'fixed',Y,Z)
    anchor('tip','edge',[P[0]+m.tip[0],c,z(m.tip[1])],'blade',[0,0,-1],Y)
    box('handle',[P[0]+m.hilt[0],c,z(m.hilt[1])],[m.hiltSize[0],high,m.hiltSize[1]])
    box('blade',[P[0]+m.edge[0],c,z(m.edge[1])],[m.edgeSize[0],m.blade+.0004,m.edgeSize[1]],'blade')
    box('swing',[P[0]-m.reach/2,c,P[2]],[m.reach+.03,.02,2*m.reach+.02],'fixed',spaces)
    access(.3,.3)
    result.bladeAngle=turn
  } else if (kind==='axe'||kind==='hatchet'||kind==='splittingMaul') {
    // The flat of the cheek below the eye and the swell of the haft carry it.
    rigs.rest=settle(m.cheekA,m.cheekB,m.knob)
    ground('cheek.back',m.cheekA,.01)
    ground('cheek.front',m.cheekB,.01)
    ground('knob',m.knob,.012)
    // A knob as thick as the head leaves the whole cheek flat on the ground.
    if (m.toeA) {
      ground('toe.back',m.toeA,.01)
      ground('toe.front',m.toeB,.01)
    }
    anchor('grip','hand',m.grip,'rest',[0,0,-1],Y)
    anchor('throat','hand',[m.eye[0],m.plane,m.eye[2]+.1],'rest',[0,0,-1],Y)
    anchor('bit','edge',m.bit,'rest',[-1,0,0],Y)
    anchor('poll','strike',[m.headAt[0]+m.headSize[0]/2-.0005,m.plane,m.eye[2]],'rest',X,Y)
    box('head',m.headAt,m.headSize,'rest')
    box('haft',m.haftAt,m.haftSize,'rest')
    access(kind==='hatchet'?.5:.8,.6)
  } else {
    throw new RangeError('Unknown cutting tool '+kind)
  }
  return result
}
