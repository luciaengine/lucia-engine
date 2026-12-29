import { X, Y, Z, O, add, sub, mul, cross, unit, hinge, compose, point } from '../math.js'

const tau=Math.PI*2
const sides=[['left',-1],['right',1]]

// Tool coordinates: hammers start at the eye with the haft along +Z and the
// face on +X. Pliers start at the pivot with the handles along +Z. restA..C
// are the three points that carry the tool on a bench, seat is the offset of
// that origin inside the centred footprint.
export const specs={
  clawHammer:{family:'garden',size:[.142,.03,.316],measures:{seat:[.0073,-.1428],
    restA:[.052,-.0145,0],restB:[-.06,-.0135,.012],restC:[0,-.0112,.285],top:.0145,length:.3,grip:.235,
    face:[.0634,.0145],peen:[-.077,.043],cheek:.0125,depth:[-.0145,.046],eye:[.0125,.0075],haft:[.0175,.0112]}},
  engineersHammer:{family:'garden',size:[.121,.027,.315],measures:{seat:[.008,-.1425],
    restA:[-.018,-.013,.01],restB:[.0505,-.013,.01],restC:[0,-.0115,.285],top:.0145,length:.3,grip:.235,
    face:[.0525,.013],peen:[-.0684,-.003],cheek:.013,depth:[-.013,.013],eye:[.01,.0055],haft:[.017,.0115]}},
  woodenMallet:{family:'garden',size:[.15,.062,.331],measures:{seat:[0,-.1095],
    restA:[-.05,-.031,-.04],restB:[.05,-.031,-.04],restC:[0,-.031,.04],top:.056,length:.275,grip:.2,
    face:[.0715,.031],peen:[-.0715,0],rake:.0035,cheek:.031,depth:[-.0475,.0475],eye:[.018,.01],haft:[.0175,.012]}},
  clubHammer:{family:'garden',size:[.109,.044,.261],measures:{seat:[0,-.106],
    restA:[-.049,-.022,-.016],restB:[.049,-.022,-.016],restC:[0,-.022,.016],top:.0235,length:.236,grip:.17,
    face:[.0544,.022],peen:[-.0544,0],cheek:.022,depth:[-.022,.022],eye:[.0135,.0085],haft:[.018,.013]}},
  tackHammer:{family:'garden',size:[.124,.021,.279],measures:{seat:[.0024,-.1305],
    restA:[-.012,-.006,-.0055],restB:[.012,-.006,-.0055],restC:[0,-.0105,.25],top:.0085,length:.27,grip:.2,
    face:[.0593,.0055],peen:[-.064,.003],cheek:.006,depth:[-.0075,.0075],eye:[.0058,.0036],haft:[.0145,.0105]}},
  ballPeenHammer:{family:'garden',size:[.098,.028,.315],measures:{seat:[.0022,-.143],
    restA:[.036,-.0135,0],restB:[-.009,-.0125,.009],restC:[0,-.0112,.28],top:.014,length:.3,grip:.23,
    face:[.0466,.0135],peen:[-.051,0],cheek:.0125,depth:[-.0125,.0125],eye:[.0105,.006],haft:[.017,.0112]}},
  // joint: leaf radius, head thickness, rivet proud. grip and lip: bearing
  // points of the lever with its handle on +X. spread: half angle at full opening.
  pincers:{family:'garden',size:[.071,.027,.215],state:{open:.25},measures:{seat:[0,-.0745],
    joint:[.0095,.011,.0006],spread:.28,nose:.033,reach:.182,grip:[.019,-.005,.166],
    lip:[-.0011,-.013,-.0309],jaw:[.019,.026],bite:.94}},
  combinationPliers:{family:'garden',size:[.072,.012,.182],state:{open:.25},measures:{seat:[0,-.0441],
    joint:[.01,.0105,.0006],spread:.26,nose:.0468,reach:.135,grip:[.0212,-.00585,.112],jaw:[.013,.0105],bite:.85}},
  sideCutters:{family:'garden',size:[.074,.011,.162],state:{open:.3},measures:{seat:[0,-.0556],
    joint:[.0085,.0095,.0006],spread:.24,nose:.025,reach:.1362,grip:[.0215,-.00535,.115],jaw:[.012,.0095],bite:.6}},
  needlePliers:{family:'garden',size:[.064,.011,.202],state:{open:.2},measures:{seat:[0,-.03],
    joint:[.0082,.009,.0006],spread:.22,nose:.0706,reach:.1306,grip:[.0205,-.0051,.112],jaw:[.0088,.009],bite:.9}},
  // Head coordinates: the fixed jaw face is x=0, the mouth opens to -Z and
  // the handle leaves at the cant angle. worm: centre x, centre z, crest radius.
  adjustableSpanner:{family:'garden',size:[.063,.014,.26],state:{open:.35},measures:{seat:[-.0137,-.0985],cant:.2618,
    restA:[-.0088,-.0065,.0419],restB:[.0153,-.0065,.0484],restC:[-.0448,-.0036,.2246],thick:[.013,.0072],
    capacity:.03,slack:.0006,pitch:.0045,worm:[.016,.019,.006],jaw:[.0112,.0285],stem:[.01,.02],handle:[.2,.0118],hole:.0045}},
  // shank: centre x, width, thickness. nut: start z, length, crest radius.
  pipeWrench:{family:'garden',size:[.066,.024,.298],state:{open:.3},measures:{seat:[.007,-.114],
    restA:[-.024,-.012,.039],restB:[.026,-.011,.011],restC:[.0104,-.0065,.2578],travel:.04,gap:.006,pitch:.004,
    shank:[-.024,.012,.014],nut:[.017,.022,.012],heel:[.032,.022,.011],handle:[.25,.013,.0065],hole:.005}},
  // hinge: axis height and z. screw: z, radius, top. washer: radius and half
  // the slot between the rails. spring: root z, length, gauge.
  handVice:{family:'garden',size:[.04,.054,.116],state:{open:.3},measures:{seat:[0,.012],
    restA:[-.0185,-.0115,-.054],restB:[.0185,-.0115,-.054],restC:[0,-.0105,.03],swing:.2,hinge:[0,.04],
    screw:[-.012,.0028,.041],pitch:.00125,seatY:.0105,washer:[.0068,.004],spring:[.024,.026,.0008],gap:.005,
    jaw:[.04,-.07,-.054]}}
}

// Lay the plane through three bearing points on y=0. The first point keeps
// its plan position, moved by the seat offset, after an optional yaw.
function settle(points,seat,yaw=0) {
  const spin=hinge(Y,yaw)
  const [p,q,r]=points.map(v=>point(spin,v))
  let n=cross(sub(q,p),sub(r,p))
  if (n[1]<0) n=mul(n,-1)
  n=unit(n)
  const axis=cross(n,Y),s=Math.hypot(...axis)
  const to=[p[0]+seat[0],0,p[2]+seat[1]]
  const tilt=s<1e-9?hinge(Y,0,p,to):hinge(mul(axis,1/s),Math.atan2(s,n[1]),p,to)
  return compose(tilt,spin)
}

function hammer(plan,{rigs,anchor,contact,box,spaces},bearing,far) {
  const m=plan.measures,[z0,z1]=m.depth,rake=m.rake??0
  // A turned poll may be rounder than the eye is deep.
  const lo=Math.min(z0,-m.face[1]),hi=Math.max(z1,m.face[1])
  rigs.rest=settle([m.restA,m.restB,m.restC],m.seat)
  for (const [i,key] of ['restA','restB','restC'].entries()) contact(bearing[i],m[key],'rest',.006)
  anchor('grip','hand',[0,0,m.grip],'rest',[0,0,-1],X)
  anchor('eye','joint',O,'rest',Z,X)
  anchor('face','strike',[m.face[0],0,0],'rest',X,[0,0,-1])
  anchor(far[0],far[1],[m.peen[0],0,m.peen[1]],'rest',[-1,0,0],[0,0,-1])
  box('head',[(m.face[0]+m.peen[0])/2,0,(lo+hi)/2],[m.face[0]-m.peen[0]+2*rake,2*Math.max(m.cheek,m.face[1]),hi-lo],'rest')
  // The haft runs through the eye and stands proud of it.
  box('haft',[0,0,(m.length-m.top)/2],[2*m.haft[0],2*m.haft[1],m.length+m.top],'rest')
  // Room for a hand to close around the grip and lift it clear.
  box('operate',[m.seat[0],.05,m.seat[1]+m.grip],[.12,.1,.16],'fixed',spaces)
}

function pliers(plan,state,{result,rigs,anchor,contact,box,spaces},role) {
  const m=plan.measures,a=state.open*m.spread,[gx,gy,gz]=m.grip
  const mirror=(p,s)=>[s*p[0],p[1],p[2]]
  const turn={left:hinge(Y,-a),right:hinge(Y,a)}
  const grips=sides.map(([name,s])=>point(turn[name],mirror(m.grip,s)))
  // Pincers bear on both lips, flat pliers on the proud pivot rivet.
  const lips=m.lip?sides.map(([name,s])=>point(turn[name],mirror(m.lip,s))):[[0,gy,0]]
  rigs.rest=settle([lips[0],lips[1]??grips[0],grips[1]],m.seat)
  if (!m.lip) contact('pivot',[0,gy,0],'rest',.004)
  for (const [name,s] of sides) {
    rigs[name]=compose(rigs.rest,turn[name])
    if (m.lip) contact('lip.'+name,mirror(m.lip,s),name,.003)
    contact('grip.'+name,mirror(m.grip,s),name,.006)
    anchor('grip.'+name,'hand',[s*gx,0,gz-.02],name,[0,0,-1],Y)
    box('jaw.'+name,[-s*m.jaw[0]/2,0,-m.nose/2],[m.jaw[0],m.jaw[1],m.nose],name)
    box('handle.'+name,[s*(gx+.007)/2,0,m.reach/2],[gx+.007,-2*gy,m.reach],name)
  }
  anchor('pivot','joint',O,'rest',Y,Z)
  anchor('jaws',role,[0,0,-m.nose*m.bite],'rest',[0,0,-1],Y)
  // Lapped leaves and rivet heads, which do not swing out with the levers.
  box('joint',O,[2*m.joint[0],m.joint[1]+2*m.joint[2],2*m.joint[0]],'rest')
  result.jawAngle=2*a
  result.opening=2*m.nose*m.bite*Math.sin(a)
  // Both handles at full spread plus the closing hand.
  const half=gx*Math.cos(m.spread)+m.reach*Math.sin(m.spread)+.04
  box('operate',[0,.03,(m.reach-m.nose)/2],[2*half,.1,m.reach+m.nose+.06],'rest',spaces)
}

function spanner(plan,state,{result,rigs,anchor,contact,box,spaces}) {
  const m=plan.measures,d=m.slack+state.open*m.capacity
  const [wx,wz]=m.worm,stem=[m.stem[0],0,m.stem[1]],[reach,boss]=m.handle
  rigs.rest=settle([m.restA,m.restB,m.restC],m.seat,m.cant)
  rigs.jaw=compose(rigs.rest,hinge(Y,0,O,[d,0,0]))
  // One worm turn moves the rack by one pitch.
  rigs.worm=compose(rigs.rest,hinge(X,-tau*d/m.pitch,[wx,0,wz]))
  // Handle axis, used for the grip, its collision and the hand clearance.
  rigs.haft=compose(rigs.rest,hinge(Y,-m.cant,stem))
  contact('head.left',m.restA,'rest',.005)
  contact('head.right',m.restB,'rest',.005)
  contact('handle',m.restC,'rest',.006)
  anchor('handle','hand',add(stem,[0,0,.13]),'haft',[0,0,-1],Y)
  anchor('hang','mount',add(stem,[0,0,reach]),'haft',Y,Z)
  anchor('adjust','operate',[wx,0,wz],'rest',X,Y)
  anchor('jaws','grip',[d/2,0,-m.jaw[1]/2],'rest',[0,0,-1],Y)
  result.opening=d
  result.wormAngle=-tau*d/m.pitch
  box('head',[.0113,0,.0085],[.0545,m.thick[0],.08],'rest')
  box('jaw',[.01225,0,-.00825],[.0435,m.thick[0]-.002,.0405],'jaw')
  box('handle',add(stem,[0,0,(.026+reach+boss)/2]),[.026,m.thick[1],reach+boss-.026],'haft')
  box('operate',add(stem,[0,.03,.1]),[.13,.09,.3],'haft',spaces)
  box('mouth',[m.capacity/2,0,-m.jaw[1]/2],[m.capacity+.03,.08,m.jaw[1]+.02],'rest',spaces)
}

function wrench(plan,state,{result,rigs,anchor,contact,box,spaces}) {
  const m=plan.measures,d=state.open*m.travel,[xs,sw,st]=m.shank,[nz,nl]=m.nut,[hz,boss,hh]=m.handle
  rigs.rest=settle([m.restA,m.restB,m.restC],m.seat)
  rigs.hook=compose(rigs.rest,hinge(Y,0,O,[0,0,-d]))
  rigs.nut=compose(rigs.rest,hinge(Z,tau*d/m.pitch,[xs,0,0]))
  contact('nut',m.restA,'rest',.004)
  contact('heel',m.restB,'rest',.004)
  contact('handle',m.restC,'rest',.006)
  anchor('handle','hand',[0,0,.17],'rest',[0,0,-1],Y)
  anchor('hang','mount',[0,0,hz],'rest',Y,Z)
  anchor('adjust','operate',[xs,0,nz+nl/2],'rest',Z,Y)
  // A pipe passes through the jaws square to the handle plane.
  anchor('jaws','grip',[.01,0,-(m.gap+d)/2],'rest',Y,[0,0,-1])
  result.opening=m.gap+d
  result.nutAngle=tau*d/m.pitch
  box('head',[.009,0,.028],[.034,m.heel[1],.056],'rest')
  box('frame',[xs,0,.028],[.032,2*m.nut[2],.048],'rest')
  box('handle',[0,0,(.036+hz+boss)/2],[.026,2*hh,hz+boss-.036],'rest')
  box('hook',[-.002,0,-.0095],[.056,.021,.027],'hook')
  box('shank',[xs,0,.042],[sw,st,.1],'hook')
  box('operate',[0,.03,.12],[.14,.1,.34],'rest',spaces)
  box('mouth',[.01,0,-(m.gap+m.travel)/2],[.05,.14,m.gap+m.travel+.02],'rest',spaces)
}

function vice(plan,state,{result,rigs,anchor,contact,box,spaces}) {
  const m=plan.measures,t=state.open*m.swing,[hy,hz]=m.hinge,[zs]=m.screw
  const [width,z0,z1]=m.jaw,pivot=[0,hy,hz],zc=(z0+z1)/2
  rigs.rest=settle([m.restA,m.restB,m.restC],m.seat)
  rigs.jaw=compose(rigs.rest,hinge(X,t,pivot))
  // The wing nut stays square to the screw. Its washer bears on the inner
  // edges of the two rails, which rise towards the jaws as the leg swings.
  const [rw,slit]=m.washer,bear=Math.sqrt(rw*rw-slit*slit)
  const rise=(m.seatY-hy)*(1/Math.cos(t)-1)+(hz-zs+bear)*Math.tan(t)
  rigs.nut=compose(rigs.rest,hinge(Y,tau*rise/m.pitch,[0,0,zs],[0,rise,zs]))
  // The leaf spring turns about its root until its tip meets that leg again.
  const [zr,ls,gauge]=m.spring,lo=gauge-m.gap/2,hi=m.gap/2
  const lean=u=>u+Math.asin(((hi-hy)-(lo-hy)*Math.cos(u)+(hz-zr)*Math.sin(u))/ls)
  rigs.spring=compose(rigs.rest,hinge(X,lean(t)-lean(0),[0,lo,zr]))
  contact('jaw.left',m.restA,'rest',.004)
  contact('jaw.right',m.restB,'rest',.004)
  contact('leg',m.restC,'rest',.005)
  anchor('hold','hand',[0,0,.01],'rest',[0,0,-1],Y)
  anchor('hinge','joint',pivot,'rest',X,Y)
  anchor('jaws','clamp',[0,0,zc],'rest',[0,0,-1],Y)
  anchor('nut','operate',[0,m.seatY+.012,zs],'nut',Y,X)
  result.opening=(hz-zc)*Math.tan(t)
  result.nutRise=rise
  result.nutAngle=tau*rise/m.pitch
  result.springAngle=lean(t)-lean(0)
  box('leg.fixed',[0,-.00575,(z0+hz+.0055)/2],[width,.0115,hz+.0055-z0],'rest')
  box('leg.moving',[0,.00575,(z0+hz+.0055)/2],[width,.0115,hz+.0055-z0],'jaw')
  box('screw',[0,m.screw[2]/2,zs],[.007,m.screw[2],.007],'rest')
  box('nut',[0,m.seatY+.01,zs],[.038,.02,.012],'nut')
  const run=Math.sqrt(ls*ls-(hi-lo)**2)
  box('spring',[0,(lo+hi-gauge)/2,zr-run/2],[.014,hi-lo+gauge,run],'spring')
  box('operate',[0,.04,-.012],[.09,.1,.15],'rest',spaces)
}

const poses={
  clawHammer:(plan,state,api)=>hammer(plan,api,['poll','claw','butt'],['claw','lever']),
  engineersHammer:(plan,state,api)=>hammer(plan,api,['cheek.peen','cheek.face','butt'],['peen','strike']),
  woodenMallet:(plan,state,api)=>hammer(plan,api,['cheek.left','cheek.right','cheek.heel'],['face.back','strike']),
  clubHammer:(plan,state,api)=>hammer(plan,api,['cheek.left','cheek.right','cheek.heel'],['face.back','strike']),
  tackHammer:(plan,state,api)=>hammer(plan,api,['cheek.claw','cheek.face','butt'],['claw','lever']),
  ballPeenHammer:(plan,state,api)=>hammer(plan,api,['poll','cheek','butt'],['ball','strike']),
  pincers:(plan,state,api)=>pliers(plan,state,api,'cut'),
  combinationPliers:(plan,state,api)=>pliers(plan,state,api,'grip'),
  sideCutters:(plan,state,api)=>pliers(plan,state,api,'cut'),
  needlePliers:(plan,state,api)=>pliers(plan,state,api,'grip'),
  adjustableSpanner:spanner,
  pipeWrench:wrench,
  handVice:vice
}

// Appends rigs, contacts, anchors, collision and clearances for one tool.
export function pose(plan,state,api) {
  const run=poses[plan.kind]
  if (!run) throw new RangeError('Unknown hardware object '+plan.kind)
  run(plan,state,api)
  return api.result
}
