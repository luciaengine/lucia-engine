import { X, Y, Z, O, hinge } from '../math.js'

// Boat, bridge and deck gear about 1900 to 1914. Everything rests on the ground.
const signs=[-1,1]
export const specs = {
  // Canvas vest with cork blocks, laid flat with the front upwards and the neck at -Z.
  corkJacket: {family:'street',size:[0.565,0.142,0.636],measures:{block:[.112,.034,.078],rows:[-.075,.095,.265],neck:[0,.075,-.27]}},
  // Lies flat. The bands take the finish of the plan.
  ringBuoy: {family:'street',size:[0.738,0.112,0.735],measures:{radius:.295,tube:.056}},
  handLantern: {family:'street',size:[0.162,0.427,0.162],state:{bail:1},measures:{pivot:.262,rise:.158,flame:.128}},
  // Stands on its object lenses. focus runs the eyepieces out.
  binoculars: {family:'street',size:[0.286,0.146,0.233],state:{focus:.3},measures:{gap:.032,eye:.142,travel:.012}},
  // Lies on its three legs. arm sweeps the index over 120 marked degrees.
  sextant: {family:'street',size:[0.219,0.099,0.203],state:{arm:.4},measures:{pivot:[0,.052,-.105],arc:.170,sweep:[.52,-.52]}},
  // Chart, parallel rulers and dividers. spread walks one ruler away from the other.
  chartSet: {family:'street',size:[0.681,0.055,0.456],state:{spread:.45},measures:{ruler:[-.045,.0036,.075],link:.052,angle:[.30,1.35]}},
  speakingTrumpet: {family:'street',size:[0.185,0.46,0.185],measures:{height:.46,grip:[.072,.255,0]}},
  boatswainsCall: {family:'street',size:[0.176,0.02,0.155],measures:{bore:.004}},
  signalFlag: {family:'street',size:[0.322,0.062,0.252],measures:{top:.060,layers:7}},
  deckMop: {family:'street',size:[0.371,1.4,0.371],measures:{grip:1.05,top:1.40}},
  // Sandstone in an iron yoke for scrubbing planks. handle swings the staff.
  holystone: {family:'street',size:[0.257,1.178,0.397],state:{handle:.8},measures:{pivot:[0,.128,0],staff:1.12,stone:[.12,.085,.085]}},
  // Two-sheave block on its cheek with both falls run out.
  tackleBlock: {family:'street',size:[0.155,0.098,0.577],state:{turn:0},measures:{sheaves:[.027,.067],radius:.056,hook:[0,.047,-.185]}},
  heavingLine: {family:'street',size:[0.371,0.075,0.299],measures:{coil:.115,fist:[.145,.0378,.115]}},
}
const poses = {
  corkJacket(m,s,{anchor,contact,surface,box,access}) {
    for (const i of signs) for (const z of [m.rows[0],m.rows[2]]) contact('back.'+i+'.'+z,[i*.14,0,z],'fixed',.04)
    anchor('neck','mount',m.neck,'fixed',X,Y)
    anchor('shoulder','hand',[.13,.10,-.27],'fixed',X,Y)
    anchor('tapes','joint',[0,.12,.12],'fixed',X,Y)
    box('jacket',[0,.08,.05],[.55,.15,.66])
    access(.7,.8)
  },
  ringBuoy(m,s,{anchor,contact,box,access}) {
    const R=m.radius
    for (const i of signs) {
      contact('x.'+i,[i*R,0,0],'fixed',.02);contact('z.'+i,[0,0,i*R],'fixed',.02)
      anchor('ring.'+(i>0?'front':'rear'),'hand',[0,m.tube,i*R],'fixed',X,Y)
      box('x.'+i,[i*R,m.tube,0],[.12,.112,.72]);box('z.'+i,[0,m.tube,i*R],[.48,.112,.12])
    }
    anchor('peg','mount',[0,m.tube,-R+m.tube],'fixed',Y,Z)
    access(.7,.9)
  },
  handLantern(m,s,{rigs,anchor,contact,box,access}) {
    rigs.bail=hinge(X,(1-s.bail)*1.62,O,[0,m.pivot,0])
    for (const i of signs) {contact('x.'+i,[i*.07,0,0],'fixed',.01);contact('z.'+i,[0,0,i*.07],'fixed',.01)}
    anchor('grip','hand',[0,m.rise,0],'bail',X,Y)
    anchor('hook','mount',[0,m.rise,0],'bail',Z,Y)
    anchor('flame','mount',[0,m.flame,0],'fixed',Y,Z)
    box('lantern',[0,.15,0],[.17,.30,.17])
    access(.4,.4)
  },
  binoculars(m,s,{rigs,anchor,contact,box,access}) {
    rigs.eyes=hinge(Y,0,O,[0,m.travel*s.focus,0])
    rigs.wheel=hinge(Y,s.focus*9,O,[0,.082,0])
    for (const i of signs) {
      contact('object.'+i,[i*m.gap,0,0],'fixed',.024)
      anchor('eye.'+i,'support',[i*m.gap,m.eye,0],'eyes',Y,Z)
      box('barrel.'+i,[i*m.gap,.072,0],[.060,.144,.060])
    }
    anchor('grip','hand',[0,.06,.03],'fixed',Y,Z)
    anchor('strap','mount',[-.15,.003,.12],'fixed',X,Y)
    access(.4,.4)
  },
  sextant(m,s,{rigs,anchor,contact,box,access,result}) {
    const a=m.sweep[0]+(m.sweep[1]-m.sweep[0])*s.arm,[x,y,z]=m.pivot
    rigs.arm=hinge(Y,a,O,[x,y,z])
    contact('leg.rear',[0,0,z],'fixed',.004)
    for (const i of signs) contact('leg.'+i,[i*.100,0,z+m.arc-.030],'fixed',.004)
    anchor('handle','hand',[.045,.026,.0],'fixed',X,Y)
    anchor('clamp','hand',[0,.012,m.arc+.012],'arm',X,Y)
    anchor('eyepiece','support',[.108,.082,-.052],'fixed',X,Y)
    box('frame',[0,.055,-.005],[.23,.11,.25])
    access(.4,.4)
    result.degrees=120*s.arm
  },
  chartSet(m,s,{rigs,anchor,contact,surface,box,access,result}) {
    const a=m.angle[0]+(m.angle[1]-m.angle[0])*s.spread,L=m.link,[x,y,z]=m.ruler
    // The free ruler stays parallel while both links turn.
    rigs.link=hinge(Y,a,O,[x,y,z]);rigs.linkB=hinge(Y,a,O,[x+.19,y,z])
    rigs.ruler=hinge(Y,0,O,[x+L*Math.cos(a),y,z-L*Math.sin(a)])
    for (const i of signs) for (const px of [-.27,.30]) contact('sheet.'+px+'.'+i,[px,0,i*.19],'fixed',.02)
    anchor('roll','hand',[-.31,.030,.18],'fixed',Z,Y)
    anchor('ruler','hand',[.09,.006,0],'ruler',X,Y)
    anchor('dividers','hand',[.235,.008,-.095],'fixed',X,Y)
    surface('sheet',[0,.002,0],[.50,.40])
    box('chart',[.02,.004,0],[.66,.008,.46]);box('roll',[-.31,.03,0],[.07,.06,.46])
    access(.5,.7)
    result.ruled=L*Math.sin(a)
  },
  speakingTrumpet(m,s,{anchor,contact,box,access}) {
    for (const i of signs) {contact('x.'+i,[i*.088,0,0],'fixed',.004);contact('z.'+i,[0,0,i*.088],'fixed',.004)}
    anchor('grip','hand',m.grip,'fixed',Y,X)
    anchor('mouth','support',[0,m.height,0],'fixed',Y,Z)
    anchor('bell','outlet',O,'fixed',[0,-1,0],Z)
    box('trumpet',[0,.23,0],[.17,.46,.17])
    access(.4,.4)
  },
  boatswainsCall(m,s,{anchor,contact,box,access}) {
    contact('ball',[-.047,0,-.045],'fixed',.003);contact('gun',[.045,0,-.043],'fixed',.003);contact('cord',[.0,0,.07],'fixed',.01)
    anchor('keel','hand',[0,.006,-.034],'fixed',X,Y)
    anchor('mouth','support',[.058,.006,-.040],'fixed',X,Y)
    anchor('cord','mount',[0,.004,.095],'fixed',X,Y)
    box('call',[.005,.008,-.04],[.125,.016,.04])
    access(.3,.3)
  },
  signalFlag(m,s,{anchor,contact,surface,box,access}) {
    for (const i of signs) for (const j of signs) contact('lie.'+i+'.'+j,[i*.10,0,j*.08],'fixed',.02)
    anchor('fold','hand',[0,.03,.115],'fixed',X,Z)
    anchor('toggle','joint',[-.158,.030,-.085],'fixed',[0,0,-1],Y)
    surface('top',[0,m.top,0],[.22,.16])
    box('flag',[0,.03,0],[.29,.06,.23])
    access(.4,.4)
  },
  deckMop(m,s,{anchor,contact,box,access}) {
    for (const i of signs) {contact('yarn.x.'+i,[i*.13,0,0],'fixed',.03);contact('yarn.z.'+i,[0,0,i*.13],'fixed',.03)}
    anchor('grip','hand',[0,m.grip,0],'fixed',Y,Z)
    anchor('lower','hand',[0,.60,0],'fixed',Y,Z)
    anchor('top','support',[0,m.top,0],'fixed',Y,Z)
    box('head',[0,.08,0],[.34,.16,.34]);box('handle',[0,.77,0],[.034,1.26,.034])
    access(.5,.6)
  },
  holystone(m,s,{rigs,anchor,contact,box,access}) {
    const [x,,z]=m.stone
    rigs.staff=hinge(X,(1-s.handle)*1.40,O,m.pivot)
    for (const i of signs) for (const j of signs) contact('stone.'+i+'.'+j,[i*(x-.02),0,j*(z-.02)],'fixed',.015)
    anchor('grip','hand',[0,.98,0],'staff',Y,Z)
    anchor('lower','hand',[0,.55,0],'staff',Y,Z)
    box('stone',[0,.043,0],[2*x,.086,2*z]);box('staff',[0,.58,0],[.034,1.08,.034],'staff')
    access(.6,.9)
  },
  tackleBlock(m,s,{rigs,anchor,contact,box,access}) {
    m.sheaves.forEach((y,i)=>{rigs['sheave.'+i]=hinge(Y,s.turn*2*Math.PI*(i?1:.5),O,[0,y,0])})
    for (const i of signs) contact('cheek.'+i,[0,0,i*.05],'fixed',.03)
    contact('fall',[-.060,0,.33],'fixed',.01)
    anchor('hook','mount',m.hook,'fixed',Y,[0,0,-1])
    anchor('shell','hand',[0,.094,0],'fixed',Z,Y)
    anchor('hauling','hand',[-.060,.0085,.36],'fixed',Z,Y)
    anchor('standing','joint',[.060,.0085,.33],'fixed',Z,Y)
    box('block',[0,.047,0],[.155,.094,.23])
    access(.5,.7)
  },
  heavingLine(m,s,{anchor,contact,box,access}) {
    for (const i of signs) {contact('x.'+i,[i*m.coil-.03,0,0],'fixed',.02);contact('z.'+i,[-.03,0,i*m.coil],'fixed',.02)}
    contact('fist',[m.fist[0],0,m.fist[2]],'fixed',.008)
    anchor('coil','hand',[-.03,.045,-m.coil],'fixed',X,Y)
    anchor('fist','hand',m.fist,'fixed',X,Y)
    anchor('end','joint',[-.18,.006,.13],'fixed',X,Y)
    box('coil',[-.03,.03,0],[.31,.06,.31]);box('fist',m.fist,[.072,.072,.072])
    access(.4,.5)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown seafaring object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
