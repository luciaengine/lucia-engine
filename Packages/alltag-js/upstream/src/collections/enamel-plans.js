// Enamel kitchen and courtyard ware, Südliche Weinstraße around 1980.
// Plans only: dimensions, rigs, supports, anchors and clearances. Three-free.
import { X, Y, Z, hinge } from '../math.js'

const S=Math.sin,C=Math.cos,signs=[-1,1]
const along=(p,d,k)=>p.map((v,i)=>v+d[i]*k)
const rotX=(v,b)=>[v[0],v[1]*C(b)-v[2]*S(b),v[1]*S(b)+v[2]*C(b)]

export const specs={
  enamelPot:{family:'market',size:[.293,.196,.22],state:{lid:0},
    measures:{radius:.105,height:.148,foot:.086,capacity:5,handleY:.118,handleReach:.04,lidLift:.11,lidTilt:.5}},
  saucepan:{family:'market',size:[.179,.104,.336],
    measures:{radius:.08,height:.078,foot:.064,capacity:1.4,lip:.007,handleY:.06,handleLength:.165,handleAngle:.24}},
  fryingPan:{family:'market',size:[.242,.084,.522],
    measures:{radius:.118,base:.09,height:.044,foot:.078,capacity:1.1,handleLength:.2,handleAngle:.2}},
  milkPot:{family:'market',size:[.156,.137,.238],
    measures:{radius:.06,height:.128,foot:.05,capacity:1,spout:.013,handleY:.078,handleLength:.1,handleAngle:.5}},
  colander:{family:'market',size:[.305,.111,.25],
    measures:{radius:.122,bottom:.072,height:.108,footHeight:.022,foot:.068,holeRadius:.0033,capacity:3.2}},
  kettle:{family:'market',size:[.333,.247,.222],state:{bail:0},
    measures:{radius:.111,height:.146,neck:.058,foot:.092,capacity:3,pivotY:.131,earX:.07,bailRise:.105,bailTravel:1.85,spoutTip:[.214,.171,0]}},
  coffeePot:{family:'market',size:[.29,.233,.156],state:{lid:0},
    measures:{base:.078,top:.05,height:.2,foot:.068,capacity:1.6,hinge:[-.064,.2075,0],lidTravel:1.75,spoutTip:[.162,.206,0]}},
  teaPot:{family:'market',size:[.302,.153,.172],state:{lid:0},
    measures:{radius:.086,height:.122,foot:.058,capacity:1.2,lidLift:.06,lidTilt:.35,spoutTip:[.157,.131,0]}},
  enamelBowl:{family:'market',size:[.268,.091,.284],
    measures:{radius:.13,height:.088,foot:.066,capacity:2.5}},
  washBasin:{family:'market',size:[.401,.098,.401],
    measures:{radius:.198,well:.168,height:.0925,foot:.105,capacity:6}},
  butterDish:{family:'market',size:[.197,.091,.131],state:{lid:0},
    measures:{length:.19,width:.124,capacity:.25,lidLift:.07,lidTilt:.3}},
  lunchPail:{family:'market',size:[.183,.209,.11],state:{bail:0},
    measures:{radius:.078,oval:.7,height:.12,foot:.066,capacity:1.4,pivotY:.104,bailRise:.094,bailTravel:2.35}},
  ladle:{family:'market',size:[.1,.092,.324],
    measures:{bowlRadius:.048,handleLength:.24,handleAngle:1.1,hook:.011,capacity:.2}},
  measuringJug:{family:'market',size:[.169,.168,.116],
    measures:{radius:.048,top:.0545,height:.16,foot:.04,capacity:1,spout:.015}}
}

// Ladle centre line in the bowl frame: sphere centre at the origin, rim in
// y=0. A riveted strap on the outside of the bowl, a rising handle and a hook
// bent back on the outer side so that it hangs on a rail.
export function ladlePath(m) {
  const R=m.bowlRadius+.0012,a=m.handleAngle,L=m.handleLength,rh=m.hook
  const D=[0,S(a),C(a)],N=[0,-C(a),S(a)],pts=[]
  for (const psi of [1.36,1.42,1.48,1.53]) pts.push([0,-R*C(psi),R*S(psi)])
  const q0=[0,0,R],k=[0,.012,R],q1=along(k,D,.012)
  for (let i=0;i<=5;i++) {
    const t=i/5
    pts.push([0,0,0].map((_,j)=>(1-t)**2*q0[j]+2*(1-t)*t*k[j]+t*t*q1[j]))
  }
  const end=along(q1,D,L-.024)
  for (let i=1;i<=8;i++) pts.push(along(q1,D,(L-.024)*i/8))
  const c=along(end,N,rh)
  for (let i=1;i<=8;i++) {
    const f=Math.PI*i/8
    pts.push([0,0,0].map((_,j)=>c[j]-N[j]*rh*C(f)+D[j]*rh*S(f)))
  }
  pts.push(along(along(c,N,rh),D,-.008))
  return {pts,D,N,hookCentre:c,grip:along(q1,D,(L-.024)*.55)}
}
// Lying on a table the bowl and the hook share the load. Tilt about X until
// the lowest strap face meets the ground; the bowl sphere touches below its centre.
export function ladleRest(m) {
  const {pts,D,N,hookCentre,grip}=ladlePath(m),R=m.bowlRadius,half=.0011
  const low=b=>Math.min(...pts.map(([,y,z])=>y*C(b)-z*S(b)))+R-half
  let lo=0,hi=1.5
  for (let i=0;i<48;i++) {const mid=(lo+hi)/2;if (low(mid)>0) lo=mid;else hi=mid}
  const beta=lo,place=p=>{const q=rotX(p,beta);return [q[0],q[1]+R,q[2]]}
  const world=pts.map(place)
  let tip=world[0]
  for (const p of world) if (p[1]<tip[1]) tip=p
  return {beta,pts,place,dir:v=>rotX(v,beta),D,N,tip,hook:place(hookCentre),grip:place(grip)}
}
// Heights of the quarter-capacity graduations inside the tapered jug.
export function jugMarks(m) {
  const floor=.0052,inner=y=>m.radius+(m.top-m.radius)*y/m.height-.0012
  const litres=y=>{
    let v=0
    for (let i=0;i<64;i++) {const h=floor+(y-floor)*(i+.5)/64;v+=Math.PI*inner(h)**2*(y-floor)/64}
    return v*1000
  }
  return [.25,.5,.75,1].map(q=>{
    let lo=floor,hi=m.height
    for (let i=0;i<40;i++) {const mid=(lo+hi)/2;if (litres(mid)<q*m.capacity) lo=mid;else hi=mid}
    return hi
  })
}

export function pose(plan,state,{result,rigs,anchor,contact,box,surface,spaces}) {
  const {kind,measures:m}=plan
  const space=(id,c,s,rig='fixed')=>box(id,c,s,rig,spaces)
  // Four supports on the pressed foot ring, 45° off the axes.
  const feet=(r,oval=1,rig='fixed')=>{
    for (let i=0;i<4;i++) {const a=(i+.5)*Math.PI/2;contact('foot.'+i,[r*C(a),0,oval*r*S(a)],rig,.004)}
  }
  const vessel=(id,r,h)=>box(id,[0,h/2,0],[2*r,h,2*r])
  const lift=(R,H,t)=>hinge(X,t?-m.lidTilt*t:0,[0,H,0],[0,H+m.lidLift*t,0])

  if (kind==='enamelPot') {
    const R=m.radius,H=m.height,t=state.lid
    rigs.lid=lift(R,H,t)
    feet(m.foot)
    vessel('body',R+.0026,H+.0024)
    for (const s of signs) {
      box('ear.'+s,[s*(R+m.handleReach/2+.001),m.handleY,0],[m.handleReach+.003,.017,.098])
      anchor('ear.'+s,'hand',[s*(R+m.handleReach-.004),m.handleY,0],'fixed',[s,0,0],Y)
    }
    box('lid',[0,H+.024,0],[2*R+.011,.048,2*R+.011],'lid')
    anchor('knob','hand',[0,H+.04,0],'lid',Y,Z)
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    space('operate',[0,H+.07,0],[2*(R+m.handleReach)+.1,.14,2*R+.06])
    space('lid.travel',[0,H+(m.lidLift+.05)/2,0],[2*R+.03,m.lidLift+.05,2*R+.03])
    result.lidLift=m.lidLift*t
    result.open=m.lidLift*t>.0105
  } else if (kind==='saucepan') {
    const R=m.radius,H=m.height,a=m.handleAngle,L=m.handleLength
    const D=[0,S(a),C(a)],U=[0,C(a),-S(a)],p0=along([0,m.handleY,R+.001],D,.012)
    feet(m.foot)
    box('body',[0,(H+.005)/2,0],[2*(R+m.lip)+.006,H+.005,2*R+.006])
    box('handle',along(p0,D,L/2),[.028,L*S(a)+.007,L*C(a)+.004])
    anchor('handle','hand',along(p0,D,L*.62),'fixed',D,U)
    anchor('eye','mount',along(p0,D,L-.015),'fixed',[0,-C(a),S(a)],D)
    for (const s of signs) anchor('lip.'+s,'outlet',[s*(R+m.lip+.0012),H+.0025,0],'fixed',[s,0,0],Y)
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    surface('floor',[0,.0052,0],[1.4*m.foot,1.4*m.foot])
    space('operate',along(p0,D,L*.62),[.12,.12,.15])
  } else if (kind==='fryingPan') {
    const R=m.radius,H=m.height,a=m.handleAngle,L=m.handleLength
    const D=[0,S(a),C(a)],U=[0,C(a),-S(a)],ts=[0,.036,R+.014],te=along(ts,D,L)
    feet(m.foot)
    vessel('pan',R+.003,H+.0024)
    box('handle',along(ts,D,L/2+.011),[.022,L*S(a)+.022,L*C(a)+.026])
    box('helper',[0,.034,-(R+.022)],[.044,.01,.038])
    anchor('handle','hand',along(ts,D,L*.55),'fixed',D,U)
    anchor('helper','hand',[0,.034,-(R+.026)],'fixed',[0,0,-1],Y)
    anchor('ring','mount',along(along(te,D,.0205),U,.0014),'fixed',X,Y)
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    surface('floor',[0,.0052,0],[1.4*m.base,1.4*m.base])
    space('operate',along(ts,D,L*.55),[.12,.12,.16])
  } else if (kind==='milkPot') {
    const R=m.radius,H=m.height,a=m.handleAngle,L=m.handleLength
    const D=[0,S(a),C(a)],U=[0,C(a),-S(a)],s0=[0,m.handleY,R+.0062],te=along(s0,D,L)
    feet(m.foot)
    vessel('body',R+.0116,H+.0022)
    box('handle',along(s0,D,(L+.018)/2),[.022,(L+.018)*S(a)+.02,(L+.018)*C(a)+.02])
    anchor('handle','hand',along(s0,D,L*.55),'fixed',D,U)
    anchor('eye','mount',along(te,D,.011),'fixed',[0,-C(a),S(a)],D)
    anchor('spout','outlet',[R+.009+m.spout,H+.004,0],'fixed',[.94,.34,0],[-.34,.94,0])
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    space('operate',along(s0,D,L*.55),[.11,.11,.13])
  } else if (kind==='colander') {
    const R=m.radius,H=m.height,yl=H-.011
    const rl=m.bottom+(R-m.bottom)*(yl-m.footHeight-.0006)/(H-m.footHeight-.0006)
    feet(m.foot)
    vessel('bowl',R+.003,H+.0024)
    for (const s of signs) {
      box('lug.'+s,[s*(rl+.019),yl,0],[.038,.006,.05])
      anchor('lug.'+s,'hand',[s*(rl+.017),yl,0],'fixed',[s,0,0],Y)
      anchor('eye.'+s,'mount',[s*(rl+.0215),yl,0],'fixed',Y,[s,0,0])
    }
    anchor('drain','outlet',[0,m.footHeight,0],'fixed',[0,-1,0],Z)
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    surface('floor',[0,m.footHeight+.0012,0],[1.35*m.bottom,1.35*m.bottom])
    space('operate',[0,H+.06,0],[2*(rl+.06),.12,2*R+.04])
    space('drain',[0,m.footHeight/2,0],[1.4*m.foot,m.footHeight,1.4*m.foot])
  } else if (kind==='kettle') {
    const pY=m.pivotY,rise=m.bailRise,angle=m.bailTravel*state.bail
    rigs.bail=hinge(X,angle?-angle:0,[0,pY,0],[0,pY,0])
    feet(m.foot)
    vessel('body',m.radius,m.height+.002)
    box('lid',[0,m.height+.013,0],[.126,.03,.126])
    box('spout',[.163,.11,0],[.118,.13,.04])
    box('bail',[0,pY+rise/2+.004,0],[2*(m.earX+.009),rise+.022,.024],'bail')
    for (const s of signs) anchor('pivot.'+s,'joint',[s*m.earX,pY,0],'fixed',X)
    anchor('grip','hand',[0,pY+rise,0],'bail',X,Y)
    anchor('knob','hand',[0,m.height+.03,0],'fixed',Y,Z)
    anchor('spout','outlet',m.spoutTip,'fixed',[.914,.406,0],[-.406,.914,0])
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    space('operate',[0,pY+rise+.045,0],[.2,.1,.13],'bail')
    space('pour',[m.spoutTip[0]+.06,m.spoutTip[1]-.06,0],[.12,.2,.12])
    result.bailAngle=angle
    result.carry=state.bail<.02
  } else if (kind==='coffeePot') {
    const P=m.hinge,angle=m.lidTravel*state.lid
    rigs.lid=hinge(Z,angle,P,P)
    feet(m.foot)
    vessel('body',m.base,m.height+.002)
    box('handle',[-.1,.12,0],[.046,.17,.02])
    box('spout',[.118,.125,0],[.09,.17,.035])
    box('lid',[-.006,m.height+.016,0],[.122,.032,.114],'lid')
    anchor('handle','hand',[-.12,.11,0],'fixed',[-1,0,0],Y)
    anchor('knob','hand',[0,m.height+.026,0],'lid',Y,X)
    anchor('hinge','joint',P,'fixed',Z)
    anchor('spout','outlet',m.spoutTip,'fixed',[.857,.514,0],[-.514,.857,0])
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,X)
    space('operate',[-.12,.11,0],[.1,.16,.12])
    space('lid.swing',[-.035,m.height+.05,0],[.17,.1,.12])
    result.lidAngle=angle
  } else if (kind==='teaPot') {
    const R=m.radius,H=m.height,t=state.lid
    rigs.lid=lift(R,H,t)
    feet(m.foot)
    vessel('body',R,H+.002)
    box('handle',[-.112,.07,0],[.052,.092,.016])
    box('spout',[.122,.085,0],[.075,.1,.036])
    box('lid',[0,H+.014,0],[.1,.034,.1],'lid')
    anchor('handle','hand',[-.13,.075,0],'fixed',[-1,0,0],Y)
    anchor('knob','hand',[0,H+.024,0],'lid',Y,Z)
    anchor('spout','outlet',m.spoutTip,'fixed',[.94,.342,0],[-.342,.94,0])
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    space('operate',[-.13,.08,0],[.09,.12,.12])
    space('lid.travel',[0,H+(m.lidLift+.04)/2,0],[.11,m.lidLift+.04,.11])
    result.lidLift=m.lidLift*t
    result.open=m.lidLift*t>.009
  } else if (kind==='enamelBowl') {
    const R=m.radius,H=m.height
    feet(m.foot)
    vessel('bowl',R+.0034,H+.0026)
    box('tab',[0,H-.0045,-(R+.011)],[.024,.004,.022])
    for (const s of signs) anchor('rim.'+s,'hand',[s*(R+.002),H,0],'fixed',[s,0,0],Y)
    anchor('eye','mount',[0,H-.0045,-(R+.0112)],'fixed',Y,[0,0,-1])
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    anchor('contents','cargo',[0,.0052,0],'fixed',Z,Y)
    surface('floor',[0,.0052,0],[1.2*m.foot,1.2*m.foot])
    space('operate',[0,H+.06,0],[2*R+.12,.12,2*R+.04])
  } else if (kind==='washBasin') {
    const R=m.radius,H=m.height
    feet(m.foot)
    vessel('basin',R+.0026,H+.0055)
    for (const s of signs) anchor('rim.'+s,'hand',[s*(R-.008),H+.004,0],'fixed',[s,0,0],Y)
    anchor('eye','mount',[0,H+.0018,-(R-.0125)],'fixed',Y,[0,0,-1])
    anchor('water','fill',[0,H-.012,0],'fixed',Y,Z)
    surface('floor',[0,.0052,0],[1.3*m.foot,1.3*m.foot])
    space('operate',[0,H+.2,.05],[.6,.4,.5])
  } else if (kind==='butterDish') {
    const hx=m.length/2-.035,hz=m.width/2-.035,t=state.lid,k=.8409
    rigs.lid=hinge(X,t?-m.lidTilt*t:0,[0,.0262,0],[0,.0262+m.lidLift*t,0])
    for (const s of signs) for (const f of signs) contact('foot.'+s+'.'+f,[s*(hx+.021)*k,0,f*(hz+.021)*k],'fixed',.004)
    box('tray',[0,.0139,0],[2*(hx+.0383),.0278,2*(hz+.0383)])
    box('cover',[0,.0586,0],[2*(hx+.0345),.065,2*(hz+.0345)],'lid')
    anchor('knob','hand',[0,.084,0],'lid',Y,Z)
    for (const s of signs) anchor('tray.'+s,'hand',[s*(hx+.037),.026,0],'fixed',[s,0,0],Y)
    anchor('butter','cargo',[0,.0052,0],'fixed',Z,Y)
    surface('tray',[0,.0052,0],[2*(hx+.012),2*(hz+.012)])
    space('operate',[0,.12,0],[.26,.12,.2])
    result.lidLift=m.lidLift*t
    result.open=m.lidLift*t>.002
  } else if (kind==='lunchPail') {
    const R=m.radius,pY=m.pivotY,rise=m.bailRise,angle=m.bailTravel*state.bail
    rigs.bail=hinge(X,angle?-angle:0,[0,pY,0],[0,pY,0])
    feet(m.foot,m.oval)
    box('body',[0,.0675,0],[2*R+.002,.135,2*R*m.oval+.004])
    box('bail',[0,pY+rise/2+.004,0],[2*(R+.0133),rise+.022,.022],'bail')
    for (const s of signs) anchor('pivot.'+s,'joint',[s*(R+.0058),pY,0],'fixed',X)
    anchor('grip','hand',[0,pY+rise,0],'bail',X,Y)
    anchor('lid','hand',[0,.145,0],'fixed',Y,Z)
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    space('operate',[0,pY+rise+.045,0],[.2,.1,.12],'bail')
    result.bailAngle=angle
    result.carry=state.bail<.02
  } else if (kind==='ladle') {
    const rest=ladleRest(m),R=m.bowlRadius,end=rest.tip[2]
    contact('bowl',[0,0,0],'fixed',.006)
    for (const s of signs) contact('hook.'+s,[s*.006,0,end],'fixed',.003)
    box('bowl',[0,.046,0],[2*R+.004,.092,2*R+.004])
    box('handle',[0,.014,(R*.5+end)/2+.004],[.02,.028,end-R*.5+.008])
    anchor('grip','hand',rest.grip,'fixed',rest.dir(rest.D),rest.dir([0,C(m.handleAngle),-S(m.handleAngle)]))
    anchor('hook','mount',rest.hook,'fixed',X,rest.dir(rest.N.map(v=>-v)))
    anchor('bowl','fill',rest.place([0,0,0]),'fixed',rest.dir(Y),rest.dir(Z))
    space('operate',rest.grip,[.1,.1,.16])
    result.restAngle=rest.beta
  } else if (kind==='measuringJug') {
    const H=m.height,marks=jugMarks(m),wall=y=>m.radius+(m.top-m.radius)*y/H
    feet(m.foot)
    vessel('body',m.top+.003,H+.007)
    box('handle',[-(m.top+.021),.093,0],[.045,.125,.018])
    box('spout',[m.top+.011,H-.004,0],[.024,.022,.03])
    anchor('handle','hand',[-.094,.1,0],'fixed',[-1,0,0],Y)
    anchor('spout','outlet',[m.top+.0008+m.spout,H+.005,0],'fixed',[1,0,0],Y)
    anchor('mouth','fill',[0,H,0],'fixed',Y,Z)
    marks.forEach((y,i)=>anchor('mark.'+i,'readout',[0,y,wall(y)+.001],'fixed',Z,Y))
    space('operate',[-.05,.09,.05],[.22,.2,.2])
    result.marks=marks
  } else throw new RangeError('Unknown enamel object '+kind)
  return result
}
