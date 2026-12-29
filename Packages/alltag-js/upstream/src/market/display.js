import { X,O,Z,hinge } from '../math.js'

export const standSpecs={
  bottle:{family:'market',size:[.072,.3,.072],measures:{capacity:.75,radius:.0355,
    panels:[{id:'wine-label',at:[0,.095,.0363],width:.106,height:.064,yaw:0,arcRadius:.0363}]}},
  chalkboard:{family:'market',size:[.545,1.08,.565],state:{fold:0},
    measures:{panels:[{id:'chalk',at:[0,.654,.0396],width:.444,height:.636,yaw:0,rig:'board'}],
      length:1.074,angle:.241}},
  marketStall:{family:'market',size:[2.24,2.38,1.68],measures:{counterHeight:.836,counter:[1.97,.78],
    panels:[{id:'produce',at:[0,.633,.424],width:.823,height:.208,yaw:0}]}}
}
export function standPose(plan,state,{rigs,anchor,contact,four,box,surface,access,spaces}) {
  const {kind,measures:m}=plan
  if (kind==='bottle') {
    for (const s of [-1,1]) {
      contact('base.x.'+s,[s*.031,0,0],'fixed',.003)
      contact('base.z.'+s,[0,0,s*.031],'fixed',.003)
    }
    anchor('neck','hand',[0,.246,0],'fixed',[0,1,0],Z)
    anchor('mouth','outlet',[0,.3,0],'fixed',[0,1,0],Z)
    box('body',[0,.15,0],plan.size)
  } else if (kind==='chalkboard') {
    const a=m.angle*(1-state.fold)+.037*state.fold,h=m.length*Math.cos(a)
    for (const s of [-1,1]) {
      const rig=s>0?'board':'brace'
      rigs[rig]=hinge(X,-s*a,[0,m.length,0],[0,h+.006,0])
      const x=s>0?.251:.207
      for (const t of [-1,1]) contact('toe.'+s+'.'+t,[t*x,0,s*m.length*Math.sin(a)])
      box('frame.'+s,[0,.536,0],[2*x+.04,m.length,.042],rig)
    }
    anchor('hinge','joint',[0,m.length,0],'board',X)
    anchor('face','display',[0,.654,.0396],'board')
    access(.44)
  } else if (kind==='marketStall') {
    four(.879,.348)
    surface('counter',[0,m.counterHeight,0],m.counter)
    for (const s of [-1,1]) for (const t of [-1,1]) {
      anchor('tie.'+s+'.'+t,'mount',[s*.879,1.96,t*.348])
      box('leg.'+s+'.'+t,[s*.879,1.03,t*.348],[.055,2.06,.055])
    }
    box('counter',[0,.424,0],[1.97,.822,.8])
    box('canopy',[0,2.168,0],[2.24,.42,1.68])
    box('sales',[0,.77,-.834],[1.98,1.54,.825],'fixed',spaces)
    access(.54,1.94)
  }
}
