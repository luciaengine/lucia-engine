import { X, Y, Z, hinge, compose } from './math.js'

const signs=[-1,1]
export const bucketMeasures={radius:.125,topRadius:.146,base:.03,lip:.3,pivot:[0,.322,0],bailRadius:.162,rest:1.98,capacity:13,staves:16}
export function bucketPose(m,state,{rigs,anchor,contact,box,spaces,result},rig='fixed') {
  const p=m.pivot, R=m.bailRadius, angle=(1-state.bail)*m.rest
  // The bail falls forward past the rim until its wire meets the staves.
  rigs.bail=compose(rigs[rig],hinge(X,angle,p))
  for (const s of signs) {
    contact('chime.x.'+s,[s*(m.radius-.008),0,0],rig)
    contact('chime.z.'+s,[0,0,s*(m.radius-.008)],rig)
    anchor('pivot.'+s,'joint',[s*(m.topRadius-.008),p[1],0],rig,[s,0,0],Y)
    box('ear.'+s,[s*(m.topRadius-.008),(m.lip+p[1]+.022)*.5,0],[.018,p[1]+.022-m.lip,.05],rig)
  }
  anchor('grip','hand',[0,p[1]+R,0],'bail',X,Y)
  anchor('hook','mount',[0,p[1]+R+.034,0],'bail',Y,Z)
  anchor('mouth','fill',[0,m.lip,0],rig,Y,Z)
  box('pail',[0,m.lip*.5,0],[2*m.topRadius,m.lip,2*m.topRadius],rig)
  box('bail',[0,p[1]+(R+.04)*.5,0],[2*R+.012,R+.04,.014],'bail')
  box('swing',[0,p[1]+(R-.025)*.5,R*.5+.015],[2*R+.05,R+.115,R+.07],rig,spaces)
  result.bailAngle=angle
  result.resting=state.bail===0
}

export const tubMeasures={height:.64,top:.365,foot:.305,wall:.026,soil:.565,ring:.066,ringY:.46,capacity:185}
export function tubPose(m,s,{anchor,contact,surface,box,access,result},load='tree') {
  for (let i=0;i<4;i++) {const a=i*Math.PI/2+Math.PI/4;contact('foot.'+i,[(m.foot-.013)*Math.sin(a),0,(m.foot-.013)*Math.cos(a)],'fixed',.03)}
  anchor(load,'cargo',[0,m.soil,0],'fixed',Y,Z)
  for (const x of signs) anchor('ring.'+x,'hand',[x*(m.top+.02),m.ringY-m.ring,0],'fixed',[x,0,0],Y)
  surface('soil',[0,m.soil,0],[m.top*1.2,m.top*1.2])
  box('tub',[0,m.height/2,0],[2*m.top,m.height,2*m.top])
  access(.7,1.2)
  result.litres=m.capacity
}
