import { X, Y, Z, O, hinge } from '../math.js'

// Office, saloon and pantry things about 1900 to 1914. They stand on a table and face +Z.
const signs=[-1,1]
export const specs = {
  // Front-strike machine. key sends one type bar to the platen, carriage runs a full line.
  typewriter: {family:'market',size:[0.342,0.286,0.324],state:{key:0,carriage:.35},measures:{pivot:[0,.085,-.008],bar:.0797,strike:2.40,platen:[0,.158,-.061],travel:.12,letter:[.01125,.0729,.125]}},
  telegraphKey: {family:'market',size:[0.167,0.057,0.102],state:{press:0},measures:{pivot:[-.012,.034,0],dip:.055,knob:[.052,.0545,0]}},
  headphones: {family:'market',size:[0.216,0.049,0.244],measures:{cup:.031,gap:.078}},
  messagePad: {family:'market',size:[0.149,0.027,0.21],measures:{half:[.074,.105],top:.016}},
  // Counter bell. press pushes the button on the dome.
  deskBell: {family:'market',size:[0.096,0.066,0.096],state:{press:0},measures:{top:.066,travel:.004}},
  roomKey: {family:'market',size:[0.146,0.011,0.042],measures:{bow:-.028,tag:[.0405,.004,.0]}},
  // Silver dish and dome. lift raises the dome over the plate and tips it.
  clocheTray: {family:'market',size:[0.488,0.182,0.323],state:{lift:0},measures:{rim:[.0215,.118],height:.182,raise:.20}},
  sodaSiphon: {family:'market',size:[0.137,0.307,0.093],state:{press:0},measures:{pivot:[-.010,.302,0],outlet:[.066,.262,0]}},
  // stopper lifts out and lies down beside the neck of the decanter.
  decanter: {family:'market',size:[0.117,0.282,0.117],state:{stopper:0},measures:{neck:.222,wine:.105}},
  flowerVase: {family:'market',size:[0.219,0.397,0.209],measures:{mouth:.182,radius:.034}},
  // Pot, milk jug, sugar bowl and two cups on their saucers.
  teaService: {family:'market',size:[0.376,0.141,0.321],state:{lid:0},measures:{pot:[-.075,0,-.055],tray:0,top:.112,jug:[.085,0,-.095],sugar:[.155,0,-.030],left:[-.115,0,.105],right:[.070,0,.095]}},
}
const feet=(contact,x,z,r=.006)=>{for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*x,0,j*z],'fixed',r)}
const ringed=(contact,r,at=O,id='foot')=>{for (const i of signs) {contact(id+'.x.'+i,[at[0]+i*r,0,at[2]],'fixed',.004);contact(id+'.z.'+i,[at[0],0,at[2]+i*r],'fixed',.004)}}
const poses = {
  typewriter(m,s,{rigs,anchor,contact,box,access,result}) {
    const t=s.key,[x,y,z]=m.pivot,shift=m.travel*(.5-s.carriage)
    rigs.bar=hinge(X,-m.strike*t*t,O,[x,y,z])
    rigs.key=hinge(Y,0,O,[0,-.011*Math.sin(Math.PI*Math.min(1,t*1.0)*.5),0])
    rigs.carriage=hinge(Y,0,O,[shift,0,0])
    feet(contact,.135,.130,.012)
    anchor('keys','support',[0,.078,.125],'fixed',X,Y)
    anchor('letter','hand',m.letter,'key',Y,Z)
    anchor('return','hand',[-.150,.195,-.040],'carriage',[0,0,1],Y)
    anchor('paper','mount',[0,m.platen[1]+.022,m.platen[2]],'carriage',X,Y)
    for (const i of signs) anchor('side.'+i,'hand',[i*.158,.035,.0],'fixed',Z,Y)
    box('frame',[0,.075,-.02],[.316,.15,.29]);box('keyboard',[0,.05,.135],[.27,.08,.09]);box('carriage',[0,.17,m.platen[2]],[.33,.06,.07],'carriage')
    access(.6,.6)
    result.column=Math.round(72*s.carriage)
  },
  telegraphKey(m,s,{rigs,anchor,contact,box,access,result}) {
    rigs.lever=hinge(Z,-m.dip*s.press,O,m.pivot)
    feet(contact,.062,.035,.008)
    anchor('knob','hand',[m.knob[0]-m.pivot[0],m.knob[1]-m.pivot[1],0],'lever',Y,X)
    anchor('line','joint',[-.066,.022,.026],'fixed',[-1,0,0],Y)
    anchor('earth','joint',[-.066,.022,-.026],'fixed',[-1,0,0],Y)
    box('base',[0,.009,0],[.155,.018,.09]);box('lever',[.010,.012,0],[.12,.02,.03],'lever')
    access(.4,.4)
    result.closed=s.press>.9
  },
  headphones(m,s,{anchor,contact,box,access}) {
    for (const i of signs) contact('cup.'+i,[i*m.gap,0,.075],'fixed',.02)
    contact('band',[0,0,-.085],'fixed',.01)
    anchor('band','hand',[0,.012,-.086],'fixed',X,Y)
    anchor('peg','mount',[0,.012,-.080],'fixed',Z,Y)
    anchor('plug','joint',[.020,.006,.135],'fixed',X,Y)
    box('set',[0,.02,.0],[.22,.04,.21])
    access(.4,.4)
  },
  messagePad(m,s,{anchor,contact,surface,box,access}) {
    const [x,z]=m.half
    feet(contact,x-.01,z-.01,.01)
    anchor('writing','support',[0,m.top,.02],'fixed',Y,[0,0,-1])
    anchor('pencil','hand',[.048,m.top+.004,.02],'fixed',Z,Y)
    anchor('edge','hand',[-x,.008,0],'fixed',Z,Y)
    surface('page',[0,m.top,.01],[.12,.17])
    box('pad',[0,m.top/2,0],[2*x,m.top,2*z])
    access(.4,.4)
  },
  deskBell(m,s,{rigs,anchor,contact,box,access}) {
    rigs.button=hinge(Y,0,O,[0,-m.travel*s.press,0])
    ringed(contact,.040)
    anchor('button','hand',[0,m.top,0],'button',Y,Z)
    box('bell',[0,.032,0],[.094,.064,.094])
    access(.3,.3)
  },
  roomKey(m,s,{anchor,contact,box,access}) {
    contact('bit',[-.075,0,.006],'fixed',.004);contact('bow',[m.bow,0,0],'fixed',.008);contact('tag',[.043,0,.004],'fixed',.015)
    anchor('bow','hand',[m.bow,.004,0],'fixed',X,Y)
    anchor('bit','joint',[-.084,.004,0],'fixed',[-1,0,0],Y)
    anchor('hook','mount',[.012,.005,.0],'fixed',X,Y)
    anchor('tag','hand',m.tag,'fixed',X,Y)
    box('key',[-.045,.005,0],[.08,.01,.03]);box('tag',m.tag,[.07,.008,.044])
    access(.3,.3)
  },
  clocheTray(m,s,{rigs,anchor,contact,box,access}) {
    const t=s.lift,[y]=m.rim
    rigs.dome=hinge(X,-.75*Math.max(0,t-.35)/.65,O,[0,y+m.raise*t,-.06*t*t])
    for (const i of signs) {contact('x.'+i,[i*.155,0,0],'fixed',.02);contact('z.'+i,[0,0,i*.105],'fixed',.02)}
    for (const i of signs) anchor('handle.'+(i>0?'right':'left'),'hand',[i*.232,.030,0],'fixed',Z,Y)
    anchor('knob','hand',[0,m.height-y-.012,0],'dome',Y,Z)
    anchor('plate','cargo',[0,.030,0],'fixed',Y,Z)
    box('tray',[0,.014,0],[.50,.028,.32])
    box('dome',[0,.075,0],[.236,.15,.236],'dome')
    access(.5,.6)
  },
  sodaSiphon(m,s,{rigs,anchor,contact,box,access}) {
    rigs.lever=hinge(Z,.38*s.press,O,m.pivot)
    ringed(contact,.036)
    anchor('neck','hand',[0,.235,0],'fixed',Y,X)
    anchor('lever','hand',[-.040,-.006,0],'lever',Z,Y)
    anchor('spout','outlet',m.outlet,'fixed',[0,-1,0],Z)
    box('bottle',[0,.12,0],[.096,.24,.096]);box('head',[.01,.275,0],[.10,.07,.04])
    access(.4,.4)
  },
  decanter(m,s,{rigs,anchor,contact,box,access}) {
    const t=s.stopper,u=Math.min(1,t/.4),v=Math.max(0,(t-.4)/.6),e=v*v*(3-2*v)
    // It comes to rest on the table on its side.
    rigs.stopper=hinge(Z,-1.357*e,O,[.082*e,(m.neck+.075*u)*(1-e)+.0172*e+.05*Math.sin(Math.PI*e),.02*e])
    ringed(contact,.044)
    anchor('neck','hand',[0,.185,0],'fixed',Y,Z)
    anchor('stopper','hand',[0,.040,0],'stopper',Y,Z)
    if (t>.3) anchor('mouth','outlet',[0,m.neck+.004,0],'fixed',Y,Z)
    box('body',[0,.07,0],[.116,.14,.116]);box('neck',[0,.18,0],[.05,.09,.05])
    access(.4,.4)
  },
  flowerVase(m,s,{anchor,contact,box,access}) {
    ringed(contact,.036)
    anchor('neck','hand',[0,.120,0],'fixed',Y,Z)
    anchor('mouth','fill',[0,m.mouth,0],'fixed',Y,Z)
    box('vase',[0,.09,0],[.11,.18,.11]);box('flowers',[0,.29,0],[.24,.19,.24])
    access(.5,.5)
  },
  teaService(m,s,{rigs,anchor,contact,box,access}) {
    const h=m.tray?.008:0,t=s.lid,u=Math.min(1,t/.35),v=Math.max(0,(t-.35)/.65),e=v*v*(3-2*v),[x,,z]=m.pot
    // The lid is set down behind the jug.
    rigs.lid=hinge(Y,0,O,[x+.092*e,h+(m.top+.055*u)*(1-e)+.0085*e+.05*Math.sin(Math.PI*e),z-.075*e])
    if (m.tray) {
      feet(contact,.17,.15)
      box('tray',[0,.004,0],[.434,.008,.398])
    } else {
      ringed(contact,.034,m.pot,'pot');ringed(contact,.019,m.jug,'jug');ringed(contact,.024,m.sugar,'sugar')
      ;[m.left,m.right].forEach((c,i)=>ringed(contact,.036,c,'saucer.'+i))
    }
    anchor('pot','hand',[x-.082,h+.066,z],'fixed',Y,X)
    anchor('spout','outlet',[x+.098,h+.100,z],'fixed',[.8,.6,0],[-.6,.8,0])
    anchor('knob','hand',[0,.026,0],'lid',Y,Z)
    ;[m.left,m.right].forEach((c,i)=>{anchor('cup.'+i,'hand',[c[0]+.046,h+.040,c[2]],'fixed',Y,X);box('cup.'+i,[c[0],h+.030,c[2]],[.14,.06,.14])})
    anchor('sugar','hand',[m.sugar[0],h+.065,m.sugar[2]],'fixed',Y,Z)
    anchor('jug','hand',[m.jug[0]+.036,h+.045,m.jug[2]],'fixed',Y,X)
    box('pot',[x,h+.06,z],[.20,.12,.12]);box('jug',[m.jug[0],h+.035,m.jug[2]],[.075,.07,.055]);box('sugar',[m.sugar[0],h+.032,m.sugar[2]],[.07,.064,.07])
    access(.5,.6)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown service object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}

export const adjust={teaService:{tray:[0,1]}}
export function fit(plan) {
  if (plan.kind!=='teaService') return
  const m=plan.measures
  if (!Number.isInteger(m.tray)) throw new RangeError('Expected a whole number for tray')
  plan.size=m.tray?[.518,.149,.398]:[.376,.141,.321]
}
