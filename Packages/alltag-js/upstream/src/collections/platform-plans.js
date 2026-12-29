import { X, Y, Z, O, hinge } from '../math.js'

// Railway platform about 1900. Long pieces run along X, travellers stand at ±Z.
const signs=[-1,1]

export const specs = {
  // Slatted seats on both sides of one shared back.
  platformBench: {family:'street',size:[2.2,.896,.98],measures:{seat:.45,depth:.38,back:.89,frames:[-.94,0,.94]}},
  // Two dials on a cast-iron post. time runs through one half day.
  postClock: {family:'street',size:[.82,3.99,.52],state:{time:.17},
    measures:{axis:3.40,radius:.36,face:.088,hour:.20,minute:.315,base:.26}},
  // Flat four-wheeled cart. roll is one turn of the wheels along +X.
  luggageTrolley: {family:'street',size:[1.76,.972,.744],state:{roll:0},
    measures:{deck:.46,bed:[1.50,.66],radius:.18,track:.33,axles:[-.52,.52],grip:[-.88,.95,0],capacity:300}},
  // Domed travelling trunk with slats and brass corners.
  travelTrunk: {family:'street',size:[.928,.543,.543],measures:{body:.36,radius:.26}},
}
const poses = {
  platformBench(m,s,{anchor,contact,surface,box,access}) {
    for (const [i,x] of m.frames.entries()) for (const s of signs) contact('foot.'+i+'.'+s,[x,0,s*.43],'fixed',.03)
    for (const s of signs) {
      const z=s*(.11+m.depth/2)
      for (const x of [-.62,0,.62]) anchor('seat.'+s+'.'+x,'seat',[x,m.seat,z],'fixed',[0,0,s],Y)
      anchor('arm.'+s,'hand',[m.frames[2],.66,s*.36],'fixed',[0,0,s],Y)
      surface('seat.'+s,[0,m.seat,z],[2.1,m.depth])
      box('seat.'+s,[0,m.seat/2,z],[2.2,m.seat,.42])
    }
    box('back',[0,.67,0],[2.2,.44,.24])
    access(.7,2.2)
  },
  postClock(m,state,{rigs,anchor,contact,box,access,result}) {
    const a=-state.time*2*Math.PI
    // The rear hands turn the other way, so both dials read clockwise.
    for (const [side,s] of [['front',1],['rear',-1]]) {
      rigs[side+'Hour']=hinge(Z,s*a,O,[0,m.axis,s*(m.face+.008)])
      rigs[side+'Minute']=hinge(Z,s*a*12,O,[0,m.axis,s*(m.face+.014)])
      anchor('dial.'+side,'mount',[0,m.axis,s*m.face],'fixed',[0,0,s],Y)
    }
    for (let i=0;i<4;i++) contact('base.'+i,[(m.base-.03)*Math.cos(i*Math.PI/2),0,(m.base-.03)*Math.sin(i*Math.PI/2)],'fixed',.03)
    box('base',[0,.31,0],[.52,.62,.52])
    box('post',[0,1.8,0],[.14,2.4,.14])
    box('head',[0,m.axis,0],[.82,.82,.22])
    access(.6,.8)
    result.hours=state.time*12
  },
  luggageTrolley(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    const turn=state.roll*2*Math.PI
    m.axles.forEach((x,i)=>{
      rigs[i?'front':'rear']=hinge(Z,-turn,O,[x,m.radius,0])
      for (const s of signs) contact('wheel.'+i+'.'+s,[x,0,s*m.track],'fixed',.02)
      box('wheels.'+i,[x,m.radius,0],[2*m.radius,2*m.radius,.8])
    })
    anchor('grip','hand',m.grip,'fixed',Z,Y)
    anchor('load','cargo',[0,m.deck,0],'fixed',Y,Z)
    surface('deck',[0,m.deck,0],[m.bed[0]-.06,m.bed[1]-.04])
    box('deck',[0,m.deck-.05,0],[m.bed[0],.10,m.bed[1]])
    box('rail',[m.grip[0]+.06,.72,0],[.18,.52,m.bed[1]])
    box('travel',[0,.9,0],[3.2,1.8,1],'fixed',spaces)
    access(.6,1.4)
    result.travel=turn*m.radius
  },
  travelTrunk(m,s,{anchor,four,box,access}) {
    four(.40,.21)
    for (const s of signs) anchor('handle.'+s,'hand',[s*.455,.24,0],'fixed',[s,0,0],Y)
    anchor('lid','support',[0,.54,0],'fixed',Y,Z)
    box('trunk',[0,.27,0],[.90,.54,.54])
    access(.6,.9)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown platform object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
