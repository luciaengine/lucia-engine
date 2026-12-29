import { X, Y, Z, O, hinge } from '../math.js'

// Hand luggage about 1900 to 1914. Pieces stand or lie on the ground and face +Z.
const signs=[-1,1]
export const specs = {
  steamerRug: {family:'street',size:[0.587,0.216,0.174],measures:{radius:.081,straps:[-.155,.155],grip:.205}},
  clothBundle: {family:'street',size:[0.37,0.3,0.372],measures:{knot:.255}},
  // Rolled umbrella and stick, laid down along X with the crook at -X.
  rolledUmbrella: {family:'street',size:[0.921,0.051,0.136],measures:{shaft:.0055,axis:.026,tip:.455}},
  walkingStick: {family:'street',size:[0.91,0.037,0.034],measures:{radius:.0105,knob:.017,tip:.455}},
}
const poses = {
  steamerRug(m,s,{anchor,contact,box,access}) {
    for (const x of [-.24,...m.straps,.24]) contact('lie.'+x,[x,0,0],'fixed',.02)
    anchor('grip','hand',[0,m.grip,0],'fixed',X,Y)
    box('roll',[0,m.radius,0],[.60,2*m.radius,2*m.radius])
    access(.5,.7)
  },
  clothBundle(m,s,{anchor,contact,box,access}) {
    for (const i of signs) {contact('x.'+i,[i*.12,0,0],'fixed',.03);contact('z.'+i,[0,0,i*.11],'fixed',.03)}
    anchor('knot','hand',[0,m.knot,0],'fixed',Y,Z)
    box('bundle',[0,.125,0],[.38,.25,.35])
    access(.5,.6)
  },
  rolledUmbrella(m,s,{anchor,contact,box,access}) {
    contact('tip',[m.tip-.01,0,0],'fixed',.005)
    contact('cover',[-.14,0,0],'fixed',.02)
    contact('crook',[-.405,0,.1],'fixed',.01)
    anchor('grip','hand',[-.40,m.axis,.0],'fixed',X,Y)
    anchor('crook','mount',[-.452,.016,.06],'fixed',X,Y)
    anchor('tip','edge',[m.tip,m.axis*.5,0],'fixed',X,Y)
    box('umbrella',[0,.026,.03],[.92,.052,.12])
    access(.5,.9)
  },
  walkingStick(m,s,{anchor,contact,box,access}) {
    contact('tip',[m.tip-.01,0,0],'fixed',.005)
    contact('knob',[-m.tip+m.knob,0,0],'fixed',.006)
    anchor('grip','hand',[-.41,m.knob,0],'fixed',X,Y)
    anchor('tip','edge',[m.tip,m.radius,0],'fixed',X,Y)
    box('stick',[0,m.knob,0],[.91,.034,.034])
    access(.4,.9)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown luggage object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
