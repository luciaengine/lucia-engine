import { X, Y, Z, O, hinge } from '../math.js'

// Goods and mooring gear of a small timber landing. +Z faces the operator.
const signs=[-1,1]
export const basket={pivotY:.176,gripRise:.218,capacity:20}
/** Rope radius, the bollard axis seen from the coil centre, and the recentring of the belayed line. */
export const coil={cordRadius:.013,post:[.74,0,0],shift:.435}

export const specs = {
  // Woven fruit basket. fill packs up to twenty apples, bail 0 lays the bow down.
  appleBasket: {family:'street',size:[.432,.405,.292],state:{fill:1,bail:1},measures:{...basket,floor:.0109}},
  // One loose apple on its lower lobes.
  apple: {family:'street',size:[.070,.070,.070],measures:{centre:.0317,radius:.0341}},
  // Hewn oak mooring post on a broad sole, with a transverse belaying pin.
  quayBollard: {family:'street',size:[.512,.466,.292],measures:{deck:.082,pin:.349,tie:.18,throat:.081,waist:[.082,.307]}},
  hempCoil: {family:'street',size:[.626,.027,.485],measures:{cordRadius:coil.cordRadius,radius:.273}},
  // Coil, bight and two turns around a post whose axis is the post anchor.
  belayedLine: {family:'street',size:[1.422,.231,.526],measures:{cordRadius:coil.cordRadius,post:.305,coil:-.435,turnY:[.148,.213]}},
}

const poses = {
  appleBasket(m,state,{result,rigs,anchor,contact,box,access,spaces}) {
    const a=-(1-state.bail)*1.48,count=Math.round(state.fill*m.capacity)
    rigs.bail=hinge(X,a,O,[0,m.pivotY,0])
    rigs.apples=rigs.fixed
    for (const s of signs) {
      contact('foot.x.'+s,[s*.14,0,0],'fixed',.006)
      contact('foot.z.'+s,[0,0,s*.103],'fixed',.006)
      anchor('pivot.'+s,'joint',[s*.2,m.pivotY,0],'fixed',X,Y)
    }
    anchor('grip','hand',[0,m.gripRise,0],'bail',X,Y)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    box('basket',[0,.083,0],[.372,.166,.285])
    box('lift',[0,.36,0],[.5,.72,.4],'fixed',spaces)
    access(.5,.6)
    result.count=count
  },
  apple(m,state,{anchor,contact,box,access}) {
    contact('lobe',O,'fixed',.012)
    anchor('stalk','hand',[0,.062,0],'fixed',Y,Z)
    box('fruit',[0,.031,0],[.070,.062,.070])
    access(.3,.3)
  },
  quayBollard(m,state,{anchor,contact,box,access,spaces}) {
    for (const s of signs) {
      for (const z of signs) contact('sole.'+s+'.'+z,[s*.235,0,z*.118],'fixed',.02)
      anchor('pin.'+s,'mount',[s*.2,m.pin,0],'fixed',[s,0,0],Y)
    }
    anchor('tie','mount',[0,m.tie,m.throat],'fixed',Z,Y)
    anchor('axis','joint',[0,m.deck,0],'fixed',Y,Z)
    box('sole',[0,m.deck/2,0],[.512,m.deck,.28])
    box('post',[0,.274,0],[2*m.throat,.384,2*m.throat])
    box('pin',[0,m.pin,0],[.446,.084,.093])
    box('belay',[0,.3,0],[1,.6,1],'fixed',spaces)
    access(.6,.7)
  },
  hempCoil(m,state,{anchor,contact,box,access}) {
    for (const s of signs) contact('lay.'+s,[s*.255,0,0],'fixed',.013)
    contact('lay.z',[0,0,-.225],'fixed',.013)
    anchor('end','hand',[.336,m.cordRadius,.089],'fixed',Z,Y)
    anchor('eye','hand',[0,m.cordRadius,0],'fixed',Y,Z)
    box('coil',[.02,m.cordRadius,0],[.64,2*m.cordRadius,.54])
    access(.5,.7)
  },
  belayedLine(m,state,{anchor,contact,box,access}) {
    for (const s of signs) contact('lay.'+s,[m.coil+s*.255,0,0],'fixed',.013)
    contact('tail',[m.post+.34,0,.285],'fixed',.013)
    anchor('post','mount',[m.post,0,0],'fixed',Y,Z)
    anchor('end','hand',[m.post+.397,m.cordRadius,.269],'fixed',X,Y)
    box('coil',[m.coil,m.cordRadius,0],[.57,2*m.cordRadius,.54])
    box('turns',[m.post,.18,0],[.21,.12,.21])
    access(.6,1.2)
  },
}

export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown quay object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
