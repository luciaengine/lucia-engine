import { X,Y,Z,O, add,sub,mul,cross,unit,clamp,hinge,compose,point,dir,identity } from '../math.js'

// Joinery and measuring kit from a village workshop, 1975 to 1985.
// Design coordinates put the working axis on X or Z. Tools that cannot lie
// flat get a rest frame that brings three real support points onto y = 0.
const T=Math.PI*2
export const specs={
  foldingRule:{family:'garden',size:[.2,.036,.016],state:{open:0},
    measures:{links:10,length:.2,width:.016,thickness:.0033,gap:.0003,joint:.0085}},
  spiritLevel:{family:'garden',size:[.6,.072,.028],
    measures:{length:.6,height:.0705,thickness:.028,plate:.0015,vial:[0,.062,.0055],plumb:[.22,.035,.0055],grip:[-.16,.036]}},
  trySquare:{family:'garden',size:[.292,.02,.165],
    measures:{blade:[.25,.04,.0018],stock:[.042,.018,.165],tang:.032}},
  markingGauge:{family:'garden',size:[.2,.058,.066],state:{set:.2},
    measures:{stem:[.2,.022],fence:[.026,.046,.066],pin:.088,travel:[.004,.144],shoe:.0008}},
  braceDrill:{family:'garden',size:[.551,.069,.177],state:{turn:0},
    measures:{pad:[-.2,.034],chuck:[.205,.0175],grip:[.052,.016],sweep:.127,bit:[.335,.006]}},
  handDrill:{family:'garden',size:[.412,.085,.17],state:{turn:0},
    measures:{handle:[-.165,.021],chuck:[.16,.0165],wheel:[-.02,.016,.054],ratio:4,crank:.044,knob:[-.085,-.075]}},
  benchPlane:{family:'garden',size:[.064,.138,.24],state:{depth:0},
    measures:{length:.24,width:.064,height:.062,sole:.011,mouth:.035,bed:Math.PI/4,iron:[.048,.0025],edge:[.0015,-.0001]}},
  blockPlane:{family:'garden',size:[.05,.049,.16],state:{mouth:0,depth:0},
    measures:{length:.16,width:.05,sole:.005,mouth:.025,bed:.349066,gap:[.0004,.004],edge:[.001,-.0001],pitch:.001}},
  woodChisel:{family:'garden',size:[.033,.033,.27],
    measures:{blade:[.02,.12,.0055],handle:[.135,.0165],tip:.135}},
  gouge:{family:'garden',size:[.034,.034,.27],
    measures:{blade:[.022,.13,.004],sweep:.016,handle:[.125,.017],tip:.145}},
  copingSaw:{family:'garden',size:[.308,.032,.14],state:{tension:0},
    measures:{blade:.165,throat:.122,frame:[.004,.01],handle:[-.16,.016],slack:.0015,turns:2}},
  hacksaw:{family:'garden',size:[.425,.03,.185],state:{tension:0},
    measures:{blade:.3,bow:.085,frame:[.012,.008],grip:.028,nut:.0095,slack:.0015,turns:3}},
  barClamp:{family:'garden',size:[.359,.032,.159],state:{open:.3,screw:0},
    measures:{bar:[.352,.022,.006],throat:.115,face:.023,slide:[.08,.32],advance:.035,pitch:.004}},
  screwClamp:{family:'garden',size:[.25,.0405,.36],state:{open:.3},
    measures:{jaw:[.25,.04,.045],spindles:[-.03,-.1],gap:[.004,.154],pitch:.005}}
}

const lift=(f,dy)=>({x:f.x,y:f.y,z:f.z,origin:add(f.origin,[0,dy,0])})
/** Rigid frame that rotates the plane through three design supports onto y = 0. */
export function settle(a,b,c) {
  let n=unit(cross(sub(b,a),sub(c,a)))
  if (n[1]>0) n=mul(n,-1)
  const axis=cross(n,[0,-1,0]),s=Math.hypot(...axis)
  const f=s<1e-12?{...identity}:hinge(unit(axis),Math.atan2(s,-n[1]),O,O)
  return lift(f,-point(f,a)[1])
}
// Brace grip sleeve as [x, radius / grip radius] and the outer bow corner as [x, bar radius].
// emit turns the same numbers, so clearance below is worked from the real sections.
export const braceGrip=[[-.05,.425],[-.049,.6875],[-.04,.925],[-.02,1],[.02,1],[.04,.925],[.049,.6875],[.05,.425]]
export const braceBow=[.092,.0058]
// Sections at full sweep as [x, radius]: sleeve, its ferrules and the sharp bow
// corners (the bent bar runs inside them, so this is the safe side).
const crank=m=>[...braceGrip.map(([x,f])=>[x,f*m.grip[1]]),[-.0505,.0086],[.0505,.0086],
  [-braceBow[0],braceBow[1]],[braceBow[0],braceBow[1]]]
// Brace: pad rim and chuck nose fix the pitch; the sweep roll brings the lowest
// grip section (foot) down onto the bench.
export function brace(m) {
  const [xp,rp]=m.pad,[xc,rc]=m.chuck
  const p=Math.atan((rp-rc)/(xp-xc)),sp=Math.sin(p),h=-(xp*sp-rp*Math.cos(p))
  const foot=crank(m).reduce((a,s)=>s[0]*sp-s[1]<a[0]*sp-a[1]?s:a)
  const q=Math.acos((h+foot[0]*sp-foot[1])/(m.sweep*Math.cos(p)))
  return {R:hinge(Z,p,O,[0,h,0]),S:[0,-Math.cos(q),-Math.sin(q)],foot}
}
/**
 * Pitch (rad) that rolls the brace up about its bit point so every crank
 * section clears y = 0 at this turn. Zero while the sweep is above the bench,
 * so the tool lies at rest at both ends of the turn; continuous in between.
 */
export function braceLift(m,turn) {
  const {R,S}=brace(m),B=point(R,[m.bit[0],0,0]),spin=hinge(dir(R,X),turn*T,point(R,O))
  let a=0
  for (const [x,r] of crank(m)) {
    // Rolling by a about Z through B lifts a point to B.y + u sin a + v cos a.
    const c=point(spin,point(R,add([x,0,0],mul(S,m.sweep)))),u=B[0]-c[0],v=c[1]-B[1]
    a=Math.max(a,Math.asin(clamp((r-B[1]-1e-4)/Math.hypot(u,v),-1,1))-Math.atan2(v,u))
  }
  return a
}
// Hand drill: handle and chuck fix the pitch. The side knob is sized to touch.
export function drill(m) {
  const [xh,rh]=m.handle,[xc,rc]=m.chuck
  const p=Math.atan((rh-rc)/(xh-xc)),h=-(xh*Math.sin(p)-rh*Math.cos(p))
  return {R:hinge(Z,p,O,[0,h,0]),knob:(m.knob[0]-xh)*Math.sin(p)+rh*Math.cos(p)}
}
const facet=(r,n)=>r*Math.cos(Math.PI/n)
export function rest(plan) {
  const {kind,measures:m}=plan
  if (kind==='trySquare') {
    // Brass face lower edge and the two lower corners of the blade end.
    const [L,w,bt]=m.blade,low=m.stock[1]/2-bt/2,z=m.stock[2]/2
    return settle([0,0,-z+.004],[L,low,z-w],[L,low,z])
  }
  if (kind==='braceDrill') return brace(m).R
  if (kind==='handDrill') return drill(m).R
  if (kind==='woodChisel') {
    const y=-m.blade[2]/2,w=m.blade[0]/2-.0005
    return settle([-w,y,m.tip],[w,y,m.tip],[0,-facet(m.handle[1],8),-.105])
  }
  if (kind==='gouge') {
    const a=facet(m.handle[1],6)
    return settle([-.004,-a,-.095],[.004,-a,-.095],[0,-.0045,m.tip-.012])
  }
  if (kind==='copingSaw') {
    const [x,r]=m.handle,h=m.frame[1]/2,z=m.throat+m.frame[0]/2
    return settle([x,-r,0],[.06,-h,z],[-.06,-h,z])
  }
  if (kind==='hacksaw') {
    const g=m.grip/2
    return settle([-.225,-g,-.08],[-.2,-g,.08],[.178,-m.nut,-.006])
  }
  return identity
}
// Block plane bed: point s metres up the ramp, offset k along its normal.
export function blockBed(m,s,k=0) {
  const c=Math.cos(m.bed),n=Math.sin(m.bed)
  return [0,s*n+k*c,m.mouth-s*c+k*n]
}

export function pose(plan,state,{result,rigs,anchor,contact,box,access,spaces}) {
  const {kind,measures:m,size}=plan
  const R=rest(plan),P=p=>point(R,p),D=v=>dir(R,v)
  if (R!==identity) rigs.rest=R
  const move=v=>hinge(Y,0,O,v)
  if (kind==='foldingRule') {
    const {length:L,width:W,thickness:t,gap:g,links:n}=m,P1=t+g,J=L/2-m.joint,top=(n-1)*P1,r=L/2+J
    rigs.link=hinge(Y,state.open*Math.PI,[J,0,0])
    for (const s of [-1,1]) for (const k of [-1,1]) contact('foot.'+s+'.'+k,[s*(L/2-.006),0,k*(W/2-.002)],'fixed',.004)
    anchor('grip','hand',[0,top+t,0],'fixed',X)
    anchor('hinge','joint',[J,top,0],'fixed',Y,X)
    anchor('end','measure',[-L/2,top+t,0],'link',[-1,0,0])
    box('pack',[0,(top-g)/2,0],[L,top-g,W])
    box('link',[0,top+t/2,0],[L,t,W],'link')
    box('swing',[J,top+t/2,r/2],[2*r+W,t+.002,r+W],'fixed',spaces)
    access(.3,.3)
    // Straight distance from the pack end to the free end of the opened link.
    const a=state.open*Math.PI
    result.reach=Math.hypot(J-r*Math.cos(a)+L/2,r*Math.sin(a))
  } else if (kind==='spiritLevel') {
    const {length:L,height:H,thickness:d}=m
    for (const s of [-1,1]) for (const k of [-1,1]) contact('sole.'+s+'.'+k,[s*(L/2-.01),0,k*(d/2-.003)],'fixed',.003)
    anchor('grip','hand',[m.grip[0],m.grip[1],0],'fixed',X)
    anchor('vial','readout',[m.vial[0],H+m.plate,0],'fixed',Y,Z)
    anchor('plumb','readout',[m.plumb[0],m.plumb[1],d/2],'fixed',Z)
    anchor('sole','reference',[0,0,0],'fixed',[0,-1,0],Z)
    box('body',[0,(H+m.plate)/2,0],[L,H+m.plate,d])
    access(.4,.7)
  } else if (kind==='trySquare') {
    const [L,w,bt]=m.blade,[sw,st,sl]=m.stock,yb=st/2,z=sl/2
    // Design coordinates: the rest rig already carries the tilt onto the blade corners.
    for (const s of [0,1]) {
      contact('stock.'+s,[0,0,(s?1:-1)*(z-.004)],'rest',.003)
      contact('tip.'+s,[L,yb-bt/2,s?z:z-w],'rest',.002)
    }
    anchor('grip','hand',[-sw/2,st,0],'rest',Z)
    anchor('blade','measure',[0,yb+bt/2,z],'rest',X)
    anchor('face','reference',[0,yb,0],'rest',X)
    box('stock',[-sw/2,st/2,0],[sw,st,sl],'rest')
    box('blade',[L/2,yb,z-w/2],[L,bt,w],'rest')
    access(.35,.4)
  } else if (kind==='markingGauge') {
    const [L,s]=m.stem,[ft,fh,fw]=m.fence,face=m.pin-m.travel[0],fx=face-ft/2,run=m.travel[1]-m.travel[0]
    rigs.fence=move([-state.set*run,0,0])
    contact('stem.butt',[-L/2+.006,m.shoe,0],'fixed',.006)
    for (const k of [-1,1]) contact('fence.'+k,[fx,0,k*(fw/2-.004)],'fence',.004)
    anchor('fence','hand',[fx,fh*.65,0],'fence',X)
    anchor('pin','tool',[m.pin,m.shoe+s+.0034,0],'fixed',Y,X)
    anchor('screw','operate',[fx,fh+.012,0],'fence',Y,X)
    box('stem',[0,m.shoe+s/2,0],[L,s,s])
    box('fence',[fx,(fh+.012)/2,0],[ft,fh+.012,fw],'fence')
    box('slide',[m.pin-run/2-.01,fh/2,0],[run+.03,fh,fw],'fixed',spaces)
    access(.3,.35)
    result.setting=m.travel[0]+state.set*run
  } else if (kind==='braceDrill') {
    const {S,foot}=brace(m),[xp,rp]=m.pad,[xc,rc]=m.chuck,[gl,rg]=m.grip,grip=mul(S,m.sweep),bit=P([m.bit[0],0,0])
    // While the sweep passes under the axis the head rolls up about the bit
    // point (lead screw set in a mark at bit height); head, bow and bit move as one.
    const a=braceLift(m,state.turn),lying=a<=0
    rigs.lift=hinge(Z,-a,bit,bit)
    rigs.head=compose(rigs.lift,R)
    rigs.crank=compose(rigs.lift,hinge(D(X),state.turn*T,P(O)))
    // The sweep only rests on the bench at a whole turn.
    const down=Math.abs(Math.sin(Math.PI*state.turn))<1e-9
    contact('pad',[xp,-rp,0],'head',.012,lying)
    contact('chuck',[xc,-rc,0],'head',.006,lying)
    contact('grip',sub(P(add(grip,[foot[0],0,0])),[0,foot[1],0]),'crank',.012,down)
    contact('tip',[m.bit[0],0,0],'rest',.003,!lying,'wall',X,Y)
    anchor('head','hand',[xp-.016,0,0],'head',[-1,0,0],Y)
    anchor('grip','hand',P(grip),'crank',D(X),D(S))
    anchor('bit','tool',bit,'crank',D(X),D(Y))
    box('head',[xp,0,0],[.03,2*rp,2*rp],'head')
    box('bow',P(mul(grip,.5)),[.3,.06,m.sweep+.04],'crank')
    box('bit',P([(xc+m.bit[0])/2,0,0]),[m.bit[0]-xc+.02,.04,.04],'crank')
    box('sweep',[0,0,0],[2*gl+.14,2*(m.sweep+rg+.01),2*(m.sweep+rg+.01)],'head',spaces)
    access(.4,.5)
    result.turnAngle=state.turn*T
    result.pitch=a
  } else if (kind==='handDrill') {
    const {knob}=drill(m),[xh,rh]=m.handle,[xc,rc]=m.chuck,[xw,yw,rw]=m.wheel,[xk,zk]=m.knob
    const crank=[xw-m.crank*Math.SQRT1_2,yw+.008,m.crank*Math.SQRT1_2]
    rigs.wheel=hinge(D(Y),-state.turn*T,P([xw,0,0]))
    rigs.spindle=hinge(D(X),state.turn*T*m.ratio,P(O))
    contact('handle',[xh,-rh,0],'rest',.012)
    contact('chuck',[xc,-rc,0],'rest',.006)
    contact('knob',[xk,-knob,zk],'rest',.01)
    anchor('crank','hand',P(add(crank,[0,.03,0])),'wheel',D(Y),D(X))
    anchor('handle','hand',[xh,0,0],'rest',[-1,0,0],Y)
    anchor('side','hand',[xk,0,zk],'rest',[0,0,-1],Y)
    anchor('bit','tool',P([xc+.008,0,0]),'spindle',D(X),D(Y))
    box('frame',[(xh+xc)/2,0,0],[xc-xh+.09,2*rh,.05],'rest')
    box('wheel',P([xw,yw+.003,0]),[2*rw,.008,2*rw],'wheel')
    box('side',[xk,0,zk],[.04,2*knob,.09],'rest')
    box('crank',[xw,yw+.035,0],[2*m.crank+.03,.07,2*m.crank+.03],'rest',spaces)
    access(.4,.5)
    result.chuckAngle=state.turn*T*m.ratio
  } else if (kind==='benchPlane') {
    const {length:L,width:W,height:H,mouth:zm,bed:a}=m,[e0,e1]=m.edge,e=e0+(e1-e0)*state.depth
    rigs.iron=move(mul([0,-Math.sin(a),Math.cos(a)],(e0-e)/Math.sin(a)))
    for (const s of [-1,1]) for (const k of [-1,1]) contact('sole.'+s+'.'+k,[s*(W/2-.004),0,k*(L/2-.008)],'fixed',.004)
    contact('edge',[0,e0,zm-e0/Math.tan(a)],'iron',.001,e<=0)
    anchor('horn','hand',[0,.125,.078],'fixed',Z)
    anchor('heel','hand',[0,H,-.085],'fixed',Z)
    anchor('edge','tool',[0,e0,zm-e0/Math.tan(a)],'iron',[0,-1,0],Z)
    anchor('strike','operate',[0,H+.006,-.104],'fixed',[0,-1,0],Z)
    box('body',[0,H/2,0],[W,H,L])
    box('horn',[0,(H+.138)/2,.08],[.026,.138-H,.05])
    box('iron',[0,.075,zm-.07],[m.iron[0],.12,.1],'iron')
    box('stroke',[0,.07,0],[.12,.14,.7],'fixed',spaces)
    access(.5,.45)
    result.projection=-e
  } else if (kind==='blockPlane') {
    const {length:L,width:W,bed:a}=m,[g0,g1]=m.gap,[e0,e1]=m.edge,e=e0+(e1-e0)*state.depth
    const shift=(e0-e)/Math.sin(a),up=[0,Math.sin(a),-Math.cos(a)]
    rigs.toe=move([0,0,(g1-g0)*state.mouth])
    rigs.lever=hinge(Y,-1.1*state.mouth,[0,0,.066])
    rigs.iron=move(mul(up,-shift))
    rigs.adjuster=hinge(up,shift/m.pitch*T,blockBed(m,.1,.007))
    for (const s of [-1,1]) for (const k of [-1,1]) contact('sole.'+s+'.'+k,[s*(W/2-.004),0,k*(L/2-.004)],'fixed',.003)
    contact('toe',[0,0,m.mouth+g0+.013],'toe',.006)
    contact('edge',blockBed(m,e0/Math.sin(a)),'iron',.001,e<=0)
    anchor('palm','hand',[0,.034,-.035],'fixed',Z)
    anchor('knob','hand',[0,.036,.066],'fixed',Z)
    anchor('lever','operate',[.014,.015,.066],'lever',X)
    anchor('adjuster','operate',blockBed(m,.1,.007),'adjuster',up)
    anchor('edge','tool',blockBed(m,e0/Math.sin(a)),'iron',[0,-1,0],Z)
    box('body',[0,size[1]/2,0],[W,size[1],L])
    box('toe',[0,.0025,m.mouth+g0+.013],[.037,.005,.026],'toe')
    box('stroke',[0,.05,0],[.1,.1,.5],'fixed',spaces)
    access(.4,.35)
    result.mouthGap=g0+(g1-g0)*state.mouth
    result.projection=-e
  } else if (kind==='woodChisel'||kind==='gouge') {
    const chisel=kind==='woodChisel',[w,,t]=m.blade,butt=-m.handle[0]-(chisel?0:.01)
    const back=chisel?-t/2:-.0045,z=chisel?m.tip:m.tip-.012,a=facet(m.handle[1],chisel?8:6)
    if (chisel) for (const s of [0,1]) contact('tip.'+s,[(s?1:-1)*(w/2-.0005),back,m.tip],'rest',.001)
    else contact('back',[0,back,z],'rest',.004)
    for (const s of chisel?[0]:[0,1]) contact('handle.'+s,[chisel?0:(s?.004:-.004),-a,chisel?-.105:-.095],'rest',.008)
    anchor('grip','hand',[0,0,-.075],'rest',Z,Y)
    anchor('edge','tool',[0,chisel?back:-.0025,m.tip],'rest',Z,Y)
    anchor('strike','strike',[0,0,butt],'rest',[0,0,-1],Y)
    box('handle',[0,0,(butt-.012)/2],[.034,.034,-butt-.012],'rest')
    box('blade',[0,0,m.tip/2],[w+.002,.014,m.tip+.024],'rest')
    box('cut',[0,0,m.tip+.06],[.06,.06,.12],'rest',spaces)
    access(.35,.3)
  } else if (kind==='copingSaw') {
    const [xh,rh]=m.handle,shift=m.slack*state.tension
    rigs.handle=hinge(D(X),state.tension*m.turns*T,P(O))
    rigs.blade=move(D([-shift,0,0]))
    contact('handle',[xh,-rh,0],'rest',.01)
    for (const s of [0,1]) contact('bow.'+s,[(s?1:-1)*.06,-m.frame[1]/2,m.throat+m.frame[0]/2],'rest',.003)
    anchor('handle','hand',P([xh,0,0]),'handle',D([-1,0,0]),D(Y))
    anchor('frame','hand',[0,0,m.throat],'rest',X)
    anchor('teeth','tool',P([0,0,-.0015]),'blade',D([0,0,-1]),D(Y))
    box('frame',[0,0,m.throat/2],[m.blade+.03,m.frame[1],m.throat+.02],'rest')
    box('handle',P([xh+.005,0,0]),[.115,2*rh,2*rh],'handle')
    box('blade',P([0,0,-.0005]),[m.blade,.002,.004],'blade')
    box('throat',[0,0,m.throat/2],[m.blade-.012,.03,m.throat-.012],'rest',spaces)
    box('stroke',[0,0,0],[m.blade+.33,.06,.2],'rest',spaces)
    result.tension=state.tension
  } else if (kind==='hacksaw') {
    const shift=m.slack*state.tension
    rigs.holder=move(D([shift,0,0]))
    rigs.nut=hinge(D(X),-state.tension*m.turns*T,P([0,0,-.006]))
    contact('grip.0',[-.225,-m.grip/2,-.08],'rest',.006)
    contact('grip.1',[-.2,-m.grip/2,.08],'rest',.006)
    contact('nut',[.178,-m.nut,-.006],'rest',.004)
    anchor('grip','hand',[-.2,0,-.03],'rest',X,Z)
    anchor('nut','operate',P([.179,0,-.006]),'nut',D(X),D(Y))
    anchor('teeth','tool',[0,0,-.0125],'rest',[0,0,-1],Y)
    box('frame',[0,0,(m.bow-.006)/2],[.34,m.frame[1],m.bow+.018],'rest')
    box('grip',[-.198,0,0],[.08,m.grip,.185],'rest')
    box('blade',[0,0,-.006],[m.blade+.012,.002,.0135],'rest')
    box('stroke',[0,0,-.03],[m.blade+.4,.08,.2],'rest',spaces)
    result.tension=state.tension
  } else if (kind==='barClamp') {
    const [s0,s1]=m.slide,x=s0+(s1-s0)*state.open,adv=m.advance*state.screw,piv=[0,.016,m.throat]
    rigs.jaw=move([x-s0,0,0])
    rigs.spindle=compose(rigs.jaw,hinge(X,adv/m.pitch*T,piv,add(piv,[-adv,0,0])))
    rigs.pad=compose(rigs.jaw,move([-adv,0,0]))
    const pad=s0-.019,opening=x-s0+pad-adv-m.face
    // Flange rims of both castings: the collar edge and the arm near the pad.
    for (const k of [0,1]) {
      contact('fixed.'+k,[k?.02:0,0,k?.12:-.017],'fixed',.003)
      contact('jaw.'+k,[k?s0-.013:s0,0,k?.12:-.017],'jaw',.003)
    }
    anchor('handle','hand',[s0+.085,.016,m.throat],'spindle',X)
    anchor('rail','hand',[(m.bar[0]+s1)/2-.04,.016,0],'fixed',X)
    anchor('fixedPad','jaw',[m.face,.016,m.throat],'fixed',X)
    anchor('pad','jaw',[pad,.016,m.throat],'pad',[-1,0,0])
    box('rail',[m.bar[0]/2-.012,.016,0],[m.bar[0],m.bar[2],m.bar[1]])
    box('fixedJaw',[.004,.016,.06],[.034,.032,.15])
    box('jaw',[s0,.016,.06],[.034,.032,.15],'jaw')
    box('handle',[s0+.085,.016,m.throat],[.11,.032,.032],'spindle')
    box('throat',[m.face+opening/2,.016,m.throat-.02],[opening,.032,.06],'fixed',spaces)
    access(.4,.45)
    result.opening=opening
  } else if (kind==='screwClamp') {
    const [L,h,d]=m.jaw,[x1,x2]=m.spindles,[g0,g1]=m.gap,g=g0+(g1-g0)*state.open
    const turn=(g-g0-(g1-g0)*specs.screwClamp.state.open)/m.pitch*T
    rigs.jaw=move([0,0,g-g0])
    rigs.spindleA=hinge(Z,turn,[x1,h/2,0])
    rigs.spindleB=compose(rigs.jaw,hinge(Z,-turn,[x2,h/2,0]))
    // Supports stay clear of the tapered tips.
    for (const [s,x] of [[-1,-L/2+.015],[1,.05]]) {
      contact('back.'+s,[x,0,-d/2],'fixed',.006)
      contact('front.'+s,[x,0,g0+d/2],'jaw',.006)
    }
    anchor('handleA','hand',[x1,h/2,-d-.06],'spindleA',[0,0,-1])
    anchor('handleB','hand',[x2,h/2,g0+d+.06],'spindleB',Z)
    anchor('tips','jaw',[L/2-.01,h/2,g/2],'fixed',X)
    box('back',[0,h/2,-d/2],[L,h,d])
    box('front',[0,h/2,g0+d/2],[L,h,d],'jaw')
    box('throat',[.02,h/2,g/2],[L-.04,h,g],'fixed',spaces)
    access(.4,.45)
    result.opening=g
  } else throw new RangeError('Unknown workshop object '+kind)
  return result
}
