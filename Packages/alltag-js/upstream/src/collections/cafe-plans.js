import { X, Y, Z, O, sub, unit, clamp, hinge, point, inverseDir } from '../math.js'

// Wine tavern seating and serving pieces, Südliche Weinstraße c. 1975–1985.
// Every moving rig is authored in its own rest frame. The emitter only reads
// measures, so geometry, contacts and clearances share one set of hinges.
export const specs = {
  bistroChair: {family:'market',size:[.48,.85,.54],
    measures:{seatHeight:.455,seat:[.40,.365],backTop:.835,tube:.0095,frontFoot:[.225,.25],rearFoot:[.215,-.255]}},
  bentwoodChair: {family:'market',size:[.464,.89,.508],
    measures:{seatHeight:.465,seatRadius:.205,seatCentre:.01,backTop:.89,ringHeight:.2,member:.0135,frontFoot:[.175,.19],rearFoot:[.165,-.235]}},
  foldingArmchair: {family:'market',size:[.56,.89,.52],state:{fold:0},
    measures:{seatHeight:.43,armHeight:.66,backTop:.88,openHalf:.25,closedHalf:.1,railInset:.036,legZ:.225,braceZ:.188,braceLow:.12,canvas:[.33,.26]}},
  canvasDeckchair: {family:'market',size:[.58,1.03,.92],state:{recline:.5},
    measures:{pivotG:.465,pivotH:.31,kneeAt:.8,headAt:1.22,railG:.83,railH:1.25,restHinge:.12,strut:.5534,
      notch:[.4,.58],notches:4,rackOffset:.025,legHalf:.255,backHalf:.21,strutHalf:.232,footRadius:.016,sling:[.42,.72],slingWidth:.38}},
  rushChair: {family:'market',size:[.5,1.02,.48],
    measures:{seatHeight:.43,front:[.23,.19],rear:[.18,-.19],backTop:.99,rake:.06,postRadius:.019,slats:3}},
  rockingChair: {family:'market',size:[.527,1,.787],state:{rock:.5},
    measures:{arcRadius:.95,runnerHalf:.37,rockLimit:.2,runnerX:.235,seatHeight:.44,backTop:1}},
  footStool: {family:'market',size:[.42,.28,.32],state:{tilt:0},
    measures:{top:[.4,.3],board:.022,pivot:[.248,.135],tiltMax:.44,propAt:.22,prop:.17,railY:.205,legTop:[.17,.12],legFoot:[.19,.145]}},
  childHighChair: {family:'market',size:[.52,1,.62],state:{tray:0},
    measures:{seatHeight:.56,armHeight:.8,backTop:.99,feet:[.25,.25,-.27],trayPivot:[.8,-.1],trayTravel:1.7,trayArmX:.21}},
  foldingTrayStand: {family:'market',size:[.53,.55,.52],state:{fold:0},
    measures:{half:.347,openAngle:.724,closedAngle:.06,outerX:.25,innerX:.222,footRadius:.014,strapX:.12,strapWidth:.05}},
  cafeTable: {family:'market',size:[.6,.72,.6],state:{tilt:0},
    measures:{topRadius:.3,height:.72,topThickness:.022,pivot:[.684,.045],footRadius:.26,tiltMax:Math.PI/2}},
  drinksTrolley: {family:'market',size:[.54,.82,.76],state:{tilt:0},
    measures:{wheelRadius:.1,axle:[.1,-.29],legZ:.29,tiers:[.2,.62],handle:[.8,.355],frameHalf:.21,track:.245,tiltMax:.14}},
  cigarAshtray: {family:'market',size:[.18,.115,.18],state:{press:0},
    measures:{radius:.087,rim:.062,opening:.0635,hingeX:.012,flapY:.0595,flapThick:.0025,collar:.022,travel:.012}},
  menuHolder: {family:'market',size:[.311,.266,.101],state:{open:1},
    measures:{leaf:[.16,.24],spread:1.13,leafGap:.006}},
  iceBucket: {family:'market',size:[.368,.561,.395],state:{grip:0},
    measures:{ringY:.55,ringRadius:.121,bucket:[.092,.118,.215],bucketBase:.3426,lug:[.16,.1244],footRadius:.2}},
}

const signs=[-1,1]
const lerp=(a,b,t)=>a+(b-a)*t
const local=(f,p)=>inverseDir(f,sub(p,f.origin))
const lift=to=>hinge(Y,0,O,to)
// Local +Y follows d, a direction in the YZ plane.
const toward=(d,at)=>hinge(X,Math.atan2(d[2],d[1]),O,at)

// Deckchair: the leg frame G and back frame H cross at the pivot C. The rest
// strut runs from G to a notch rack under H, which fixes the angle between the
// frames; both round foot rails then rest on the floor.
export function deckchair(m,t) {
  const d2=lerp(m.notch[0],m.notch[1],t),d1=m.pivotG-m.restHinge,off=m.rackOffset
  const reach=alpha=>{
    const bz=-Math.cos(alpha),by=Math.sin(alpha)
    const nz=d2*bz-off*by+d1,ny=d2*by+off*bz
    return Math.hypot(nz,ny)
  }
  let lo=.3,hi=2.6
  for (let i=0;i<48;i++) {const mid=(lo+hi)/2; if (reach(mid)<m.strut) lo=mid; else hi=mid}
  const alpha=(lo+hi)/2
  const ta=Math.atan2(-m.pivotH*Math.sin(alpha),-(m.pivotG+m.pivotH*Math.cos(alpha))),tb=ta-alpha
  const a=[0,Math.sin(ta),Math.cos(ta)],b=[0,Math.sin(tb),Math.cos(tb)]
  const C=[0,-m.pivotG*a[1]+m.footRadius,0]
  const footG=[0,C[1]+m.pivotG*a[1],m.pivotG*a[2]],footH=[0,C[1]-m.pivotH*b[1],-m.pivotH*b[2]]
  const legs=toward([0,-a[1],-a[2]],footG),back=toward(b,footH)
  const R=point(legs,[0,m.restHinge,0]),N=point(back,[0,m.pivotH+d2,-off])
  const rest=toward(unit(sub(N,R)),R)
  const K=point(legs,[0,m.kneeAt,0]),H=point(back,[0,m.headAt,0])
  const Q=crease(K,H,m.sling[0],m.sling[1])
  return {alpha,C,footG,footH,legs,back,rest,K,H,Q,notch:d2,
    slingSeat:toward(unit(sub(Q,K)),K),slingBack:toward(unit(sub(Q,H)),H)}
}
// Lower intersection of two circles in the YZ plane: the sling's sitting crease.
function crease(P,S,a,c) {
  const dy=S[1]-P[1],dz=S[2]-P[2],d=Math.hypot(dy,dz),uy=dy/d,uz=dz/d
  const along=clamp((a*a-c*c+d*d)/(2*d),-a,a),h=Math.sqrt(Math.max(0,a*a-along*along))
  const p=[0,P[1]+uy*along+uz*h,P[2]+uz*along-uy*h],q=[0,P[1]+uy*along-uz*h,P[2]+uz*along+uy*h]
  return p[1]<q[1]?p:q
}
// Director's armchair: side frames close in X, the X braces scissor and lift
// the seat rails out of their cradles while the canvas halves fold down.
export function armchair(m,f) {
  const W=lerp(m.openHalf,m.closedHalf,f),p=W-m.railInset,p0=m.openHalf-m.railInset
  const L=Math.hypot(2*p0,m.seatHeight-m.braceLow),ys=m.braceLow+Math.sqrt(L*L-4*p*p)
  return {W,p,p0,L,ys,yc:(ys+m.braceLow)/2,angle:Math.atan2(m.braceLow-ys,2*p),
    beta:Math.acos(clamp(p/p0)),gamma:Math.acos(clamp(W/m.openHalf))}
}

// Ashtray flap angle that keeps the finger pad (at x = collar, lowered by the
// plunger) exactly on the rotated top face of a flap hinged at hingeX.
export function flapAngle(m,press) {
  const d=m.collar-m.hingeX,t=m.flapThick/2,s=press*m.travel
  return Math.asin(t/Math.hypot(d,s-t))-Math.atan2(t-s,d)
}

export function pose(plan,state,{result,rigs,anchor,contact,box,surface,access,spaces}) {
  const {kind,measures:m,size}=plan
  if (!rigs.fixed) rigs.fixed=hinge()

  if (kind==='bistroChair') {
    const h=m.seatHeight
    for (const s of signs) {
      contact('foot.front.'+s,[s*m.frontFoot[0],0,m.frontFoot[1]],'fixed',.013)
      contact('foot.rear.'+s,[s*m.rearFoot[0],0,m.rearFoot[1]],'fixed',.013)
    }
    box('seat',[0,h-.03,.015],[.42,.06,.39])
    box('back',[0,(h+m.backTop)/2+.02,-.225],[.38,m.backTop-h-.04,.1])
    box('legs',[0,(h-.06)/2,0],[.47,h-.06,.53])
    surface('seat',[0,h,.015],[.34,.3])
    anchor('sit','seat',[0,h,.03])
    anchor('carry','hand',[0,m.backTop-m.tube,-.278],'fixed',[0,0,-1],Y)
    access(.55,.6)
  } else if (kind==='bentwoodChair') {
    const h=m.seatHeight
    for (const s of signs) {
      contact('foot.front.'+s,[s*m.frontFoot[0],0,m.frontFoot[1]],'fixed',.012)
      contact('foot.rear.'+s,[s*m.rearFoot[0],0,m.rearFoot[1]],'fixed',.012)
    }
    box('seat',[0,h-.015,m.seatCentre],[m.seatRadius*2,.03,m.seatRadius*2])
    box('back',[0,(h+m.backTop)/2,-.225],[.36,m.backTop-h,.1])
    box('legs',[0,(h-.03)/2,-.02],[.38,h-.03,.46])
    surface('seat',[0,h-.004,m.seatCentre],[.25,.25])
    anchor('sit','seat',[0,h,m.seatCentre+.02])
    anchor('carry','hand',[0,m.backTop-m.member,-.27],'fixed',[0,0,-1],Y)
    access(.55,.6)
  } else if (kind==='foldingArmchair') {
    const k=armchair(m,state.fold)
    for (const s of signs) {
      rigs['side.'+s]=lift([s*k.W,0,0])
      rigs['rail.'+s]=lift([s*k.p,k.ys,0])
      rigs['seat.'+s]=hinge(Z,s*k.beta,O,[s*k.p,k.ys,0])
      rigs['back.'+s]=hinge(Y,-s*k.gamma,O,[s*k.W,0,-m.legZ])
      for (const f of signs) contact('foot.'+s+'.'+f,[0,0,f*m.legZ],'side.'+s,.016)
      anchor('arm.'+s,'hand',[0,m.armHeight+.011,.06],'side.'+s,Z)
      box('side.'+s,[0,m.backTop/2,0],[.06,m.backTop,2*m.legZ+.04],'side.'+s)
    }
    for (const [plane,z] of [['front',1],['back',-1]]) {
      rigs['brace.'+plane+'.a']=hinge(Z,k.angle,O,[0,k.yc,z*(m.braceZ+.007)])
      rigs['brace.'+plane+'.b']=hinge(Z,-k.angle,O,[0,k.yc,z*(m.braceZ-.007)])
      anchor('pivot.'+plane,'joint',O,'brace.'+plane+'.a',Z)
    }
    box('braces',[0,(k.ys+m.braceLow)/2,0],[2*k.p+.04,k.ys-m.braceLow+.04,2*m.braceZ+.03])
    box('seat',[0,k.ys-(k.ys-m.braceLow)*.25,0],[2*k.p+.03,(k.ys-m.braceLow)*.5+.03,m.canvas[0]+.01])
    box('back',[0,.73,-m.legZ-.02],[2*k.W,.27,.03+(k.gamma>0?Math.sin(k.gamma)*m.openHalf:0)])
    anchor('lift','hand',[0,k.ys,0],'fixed',Y,Z)
    if (state.fold<.001) {
      surface('seat',[0,k.ys,0],[2*k.p-.04,m.canvas[0]])
      anchor('sit','seat',[0,k.ys,.02])
    }
    box('fold',[0,.45,0],[2*m.openHalf+.08,.9,2*m.legZ+.1],'fixed',spaces)
    access(.6,.6)
    result.seatRail=k.ys
    result.width=2*k.W
  } else if (kind==='canvasDeckchair') {
    const k=deckchair(m,state.recline)
    Object.assign(rigs,{legs:k.legs,back:k.back,rest:k.rest,slingSeat:k.slingSeat,slingBack:k.slingBack})
    for (const s of signs) {
      contact('foot.rear.'+s,local(k.legs,[s*m.legHalf,0,k.footG[2]]),'legs',m.footRadius)
      contact('foot.front.'+s,local(k.back,[s*m.backHalf,0,k.footH[2]]),'back',m.footRadius)
      anchor('pivot.'+s,'joint',[s*m.legHalf,m.pivotG,0],'legs',X)
    }
    for (let i=0;i<m.notches;i++) {
      anchor('notch.'+i,'joint',[0,m.pivotH+lerp(m.notch[0],m.notch[1],i/(m.notches-1)),-m.rackOffset],'back',X)
    }
    anchor('adjust','hand',[0,m.strut,0],'rest',[0,0,-1],Y)
    anchor('carry','hand',[0,m.headAt,0],'back',X)
    anchor('sit','seat',[0,m.sling[0]-.04,.01],'slingSeat')
    surface('sling',[0,m.sling[0]*.5,0],[m.slingWidth,m.sling[0]],'slingSeat')
    box('legs',[0,m.railG/2,0],[2*m.legHalf+.04,m.railG,.05],'legs')
    box('back',[0,m.railH/2,0],[2*m.legHalf,m.railH,.05],'back')
    box('rest',[0,m.strut/2,0],[2*m.strutHalf+.03,m.strut,.04],'rest')
    box('sling.seat',[0,m.sling[0]/2,0],[m.slingWidth,m.sling[0],.02],'slingSeat')
    box('sling.back',[0,m.sling[1]/2,0],[m.slingWidth,m.sling[1],.02],'slingBack')
    access(.6,.62)
    result.alpha=k.alpha
    result.notch=Math.round(state.recline*(m.notches-1))
    result.crease=k.Q
  } else if (kind==='rushChair') {
    const h=m.seatHeight
    for (const s of signs) {
      contact('foot.front.'+s,[s*m.front[0],0,m.front[1]],'fixed',.019)
      contact('foot.rear.'+s,[s*m.rear[0],0,m.rear[1]],'fixed',.019)
    }
    box('seat',[0,h,0],[2*m.front[0]+.04,.06,m.front[1]-m.rear[1]+.04])
    box('back',[0,(h+m.backTop)/2,m.rear[1]-m.rake/2],[2*m.rear[0]+.04,m.backTop-h,.08])
    box('legs',[0,h/2,0],[2*m.front[0]+.04,h,m.front[1]-m.rear[1]+.04])
    surface('seat',[0,h+.02,0],[.3,.28])
    anchor('sit','seat',[0,h+.02,.02])
    for (const s of signs) anchor('post.'+s,'hand',[s*m.rear[0],m.backTop-.05,m.rear[1]-m.rake],'fixed',[0,0,-1],Y)
    access(.55,.6)
  } else if (kind==='rockingChair') {
    const R=m.arcRadius,theta=(.5-state.rock)*2*m.rockLimit
    rigs.rocker=hinge(X,theta,[0,R,0],[0,R,R*theta])
    for (const s of signs) contact('runner.'+s,[s*m.runnerX,R-R*Math.cos(theta),R*Math.sin(theta)],'rocker',.016)
    for (const s of signs) anchor('arm.'+s,'hand',[s*.25,.655,.05],'rocker',Z)
    anchor('push','hand',[0,m.backTop,-.385],'rocker',[0,0,-1],Y)
    anchor('sit','seat',[0,m.seatHeight,.03],'rocker')
    surface('seat',[0,m.seatHeight,.02],[.36,.3],'rocker')
    box('frame',[0,.51,-.03],[.53,1.02,.84],'rocker')
    box('rock',[0,.5,0],[.56,1,1.12],'fixed',spaces)
    access(.6,.62)
    result.rockAngle=theta
  } else if (kind==='footStool') {
    const phi=state.tilt*m.tiltMax,piv=[0,m.pivot[0],m.pivot[1]]
    rigs.top=hinge(X,phi,piv,piv)
    const P=point(rigs.top,[0,m.pivot[0]-.01,m.pivot[1]-m.propAt]),dy=P[1]-m.railY
    const F=[0,m.railY,P[2]+Math.sqrt(Math.max(0,m.prop**2-dy*dy))]
    rigs.prop=toward(unit(sub(F,P)),P)
    for (const s of signs) for (const f of signs) contact('foot.'+s+'.'+f,[s*m.legFoot[0],0,f*m.legFoot[1]],'fixed',.015)
    const top=m.pivot[0]+m.board
    box('base',[0,m.pivot[0]/2,0],[2*m.legFoot[0]+.03,m.pivot[0],2*m.legFoot[1]+.03])
    box('top',[0,top-m.board/2+.003,0],[m.top[0],m.board+.006,m.top[1]],'top')
    surface('rest',[0,top+.006,-.01],[m.top[0]-.04,m.top[1]-.04],'top')
    anchor('feet','support',[0,top+.006,-.03],'top',[0,0,-1],Y)
    anchor('lift','hand',[0,top,-m.top[1]/2],'top',[0,0,-1],Y)
    anchor('prop','joint',[0,m.prop,0],'prop',X)
    access(.45,.5)
    result.tiltAngle=phi
    result.propFoot=F
  } else if (kind==='childHighChair') {
    const piv=[0,m.trayPivot[0],m.trayPivot[1]],h=m.seatHeight
    rigs.tray=hinge(X,-state.tray*m.trayTravel,piv,piv)
    for (const s of signs) {
      contact('foot.front.'+s,[s*m.feet[0],0,m.feet[1]],'fixed',.015)
      contact('foot.rear.'+s,[s*m.feet[0],0,m.feet[2]],'fixed',.015)
      anchor('trayPivot.'+s,'joint',[s*m.trayArmX,piv[1],piv[2]],'tray',X)
    }
    anchor('tray','hand',[0,.845,.335],'tray',Z)
    anchor('sit','seat',[0,h,0])
    box('chair',[0,m.backTop/2,-.01],[.5,m.backTop,.54])
    box('tray',[0,.845,.21],[.47,.04,.26],'tray')
    if (state.tray<.001) surface('tray',[0,.852,.21],[.42,.21],'tray')
    access(.55,.6)
  } else if (kind==='foldingTrayStand') {
    const a=lerp(m.openAngle,m.closedAngle,state.fold),l=m.half
    const h=l*Math.cos(a)+m.footRadius,d=l*Math.sin(a),top=h+l*Math.cos(a)
    const c=l*Math.sin(m.openAngle),beta=Math.acos(clamp(d/c))
    rigs.outer=hinge(X,-a,O,[0,h,0])
    rigs.inner=hinge(X,a,O,[0,h,0])
    rigs['strap.rear']=hinge(X,beta,O,[0,top,-d])
    rigs['strap.front']=hinge(X,-beta,O,[0,top,d])
    for (const s of signs) {
      contact('foot.front.'+s,local(rigs.outer,[s*(m.outerX-.01),0,d]),'outer',m.footRadius)
      contact('foot.rear.'+s,local(rigs.inner,[s*(m.innerX-.01),0,-d]),'inner',m.footRadius)
      anchor('pivot.'+s,'joint',[s*m.outerX,0,0],'outer',X)
    }
    anchor('carry','hand',[0,l,0],'outer',X)
    if (state.fold<.001) {
      surface('tray',[0,top+.015,0],[2*m.innerX,2*c])
      anchor('tray','support',[0,top+.015,0])
    }
    box('frames',[0,top/2,0],[2*m.outerX+.03,top+.02,2*d+.05])
    box('straps',[0,top-(c*Math.sin(beta))/2,0],[2*m.strapX+m.strapWidth,c*Math.sin(beta)+.02,2*d+.02])
    access(.5,.6)
    result.foldAngle=a
  } else if (kind==='cafeTable') {
    const piv=[0,m.pivot[0],m.pivot[1]]
    rigs.top=hinge(X,state.tilt*m.tiltMax,piv,piv)
    for (let i=0;i<3;i++) {
      const a=-Math.PI/2+i*Math.PI*2/3
      contact('foot.'+i,[Math.cos(a)*m.footRadius,0,Math.sin(a)*m.footRadius],'fixed',.018)
    }
    const r=m.topRadius
    box('top',[0,m.height-m.topThickness/2,0],[2*r,m.topThickness,2*r],'top')
    box('base',[0,(m.height-.03)/2,0],[2*m.footRadius+.04,m.height-.03,2*m.footRadius+.04])
    anchor('edge','hand',[0,m.height-m.topThickness/2,r],'top',Z)
    anchor('latch','hand',[0,m.pivot[0]-.025,-.065],'fixed',[0,0,-1],Y)
    anchor('tilt','joint',piv,'fixed',X)
    if (state.tilt<.001) {
      surface('tabletop',[0,m.height,0],[1.414*r,1.414*r],'top')
      anchor('serve','cargo',[0,m.height,0],'top',Z)
    }
    access(.6,.7)
  } else if (kind==='drinksTrolley') {
    const ax=[0,m.axle[0],m.axle[1]]
    rigs.body=hinge(X,-state.tilt*m.tiltMax,ax,ax)
    for (const s of signs) {
      contact('wheel.'+s,[s*m.track,0,m.axle[1]],'fixed',.02)
      contact('leg.'+s,[s*m.frameHalf,0,m.legZ],'body',.014,state.tilt<.001)
    }
    anchor('handle','hand',[0,m.handle[0],m.handle[1]],'body',Z)
    for (let i=0;i<4;i++) anchor('bottle.'+i,'cargo',[(i%2-.5)*.2,m.tiers[0]+.012,(Math.floor(i/2)-.5)*.2-.04],'body',Z)
    surface('upper',[0,m.tiers[1]+.008,0],[.38,.52],'body')
    box('body',[0,m.handle[0]/2,.02],[2*m.frameHalf+.03,m.handle[0],.7],'body')
    box('wheels',[0,m.wheelRadius,m.axle[1]],[2*m.track+.03,2*m.wheelRadius,2*m.wheelRadius])
    box('push',[0,.6,.75],[.6,1.2,.7],'fixed',spaces)
    access(.6,.6)
  } else if (kind==='cigarAshtray') {
    const theta=flapAngle(m,state.press)
    rigs.plunger=lift([0,-state.press*m.travel,0])
    for (const s of signs) rigs['flap.'+s]=hinge(Z,-s*theta,[s*m.hingeX,m.flapY,0],[s*m.hingeX,m.flapY,0])
    for (let i=0;i<3;i++) {
      const a=Math.PI/2+i*Math.PI*2/3
      contact('felt.'+i,[Math.cos(a)*.058,0,Math.sin(a)*.058],'fixed',.008)
      anchor('rest.'+i,'cargo',[Math.cos(a)*(m.radius-.008),m.rim-.006,Math.sin(a)*(m.radius-.008)],'fixed',[Math.cos(a),0,Math.sin(a)])
    }
    anchor('knob','hand',[0,.108,0],'plunger',[0,-1,0],Z)
    anchor('ash','fill',[0,m.flapY+.002,0],'fixed',Y,Z)
    box('bowl',[0,m.rim/2,0],[2*m.radius,m.rim,2*m.radius])
    box('knob',[0,.09,0],[.035,.05,.035],'plunger')
    access(.3,.3)
    result.flapAngle=theta
  } else if (kind==='menuHolder') {
    const psi=state.open*m.spread
    rigs['leaf.a']=hinge(Y,psi)
    rigs['leaf.b']=hinge(Y,-psi)
    contact('base',[0,0,0],'fixed',.03)
    for (const [leaf,s] of [['a',1],['b',-1]]) {
      contact('glide.'+leaf,[s*m.leafGap,0,m.leaf[0]],'leaf.'+leaf,.006)
      anchor('card.'+leaf,'readout',[s*.012,m.leaf[1]/2+.012,m.leaf[0]/2+.01],'leaf.'+leaf,[s,0,0],Y)
      box('leaf.'+leaf,[s*m.leafGap,m.leaf[1]/2+.008,m.leaf[0]/2+.008],[.012,m.leaf[1]+.016,m.leaf[0]+.016],'leaf.'+leaf)
    }
    anchor('pin','hand',[0,m.leaf[1]+.015,0],'fixed',Y,Z)
    box('base',[0,.006,0],[.07,.012,.06])
    access(.35,.35)
  } else if (kind==='iceBucket') {
    const [rb,rt,h]=m.bucket,y0=m.bucketBase
    for (const s of signs) {
      rigs['handle.'+s]=hinge(Z,s*state.grip*Math.PI/2,O,[s*m.lug[1],y0+m.lug[0],0])
      anchor('handle.'+s,'hand',[0,-.044,0],'handle.'+s,Z,[s,0,0])
    }
    for (let i=0;i<3;i++) {
      const a=Math.PI/6+i*Math.PI*2/3
      contact('foot.'+i,[Math.cos(a)*m.footRadius,0,Math.sin(a)*m.footRadius],'fixed',.011)
    }
    anchor('bottle','cargo',[0,y0+.006,0],'fixed',Y,Z)
    anchor('mouth','fill',[0,y0+h,0],'fixed',Y,Z)
    box('bucket',[0,y0+h/2+.004,0],[2*rt+.01,h+.008,2*rt+.01])
    box('stand',[0,m.ringY/2,0],[2*m.footRadius+.02,m.ringY,2*m.footRadius+.02])
    access(.45,.5)
    result.bucketRim=y0+h
  } else {
    throw new RangeError('Unknown cafe object '+kind)
  }
  return result
}
