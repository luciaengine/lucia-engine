import { Y, Z } from '../math.js'

// Gas and electric light of about 1900 to 1910: a street lantern, a tall lattice lamp for a forecourt and a desk lamp.
const signs=[-1,1],{max,SQRT1_2}=Math

export const specs={
  // Four-sided glazed head on a fluted post. The ladder bar runs along X.
  gasLantern: {family:'street',size:[.70,3.95,.46],measures:{height:3.95,head:.97,bar:.34}},
  // Riveted iron foot on a stone plinth, four curved lattice legs round a pole and four arms on the diagonals.
  // height is the tip of the mast, plinth the top of the stone, reach the distance from the pole to each lamp.
  latticeLamp: {family:'street',size:[3.142,14,3.142],measures:{height:14,plinth:.95,reach:1.66}},
  // Tin shade with a white inside, on a cast foot. Stands on a desk with its long side along X.
  deskLamp: {family:'street',size:[.56,.56,.42],measures:{height:.56,width:.56,depth:.42}},
}
/** Measures a caller may set through planObject(kind,{measures}), with their limits. */
export const adjust={
  gasLantern:{height:[2.8,5.5]},
  latticeLamp:{height:[12.6,30],plinth:[.15,1.6],reach:[1.2,2.4]},
  deskLamp:{height:[.42,.75],width:[.32,.9],depth:[.28,.7]},
}
const mm=v=>Math.round(v*1000)/1000
/** Heights of the lattice lamp above the ground, all carried by the plinth. */
export function lampFrame({plinth:p}) {
  return {box:[p,p+1.05],bell:p+2.1,chest:p+3.05,neck:p+3.5,ring:p+5.55,arm:[p+7.1,p+7.6],stay:p+9,cage:[p+9.25,p+10.55],half:.56,waist:.36}
}
export function fit(plan) {
  const m=plan.measures
  if (plan.kind==='gasLantern') plan.size=[.70,m.height,.46]
  else if (plan.kind==='latticeLamp') {
    if (m.height<lampFrame(m).cage[1]+1) throw new RangeError('The mast must rise above its cage')
    const wide=mm(2*max((m.reach+.42)*SQRT1_2+.1,m.reach*SQRT1_2+.35))
    plan.size=[wide,m.height,wide]
  } else if (plan.kind==='deskLamp') plan.size=[m.width,m.height,m.depth]
}

const poses={
  gasLantern(m,s,{anchor,contact,box,access}) {
    for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*.12,0,j*.12],'fixed',.04)
    anchor('light','mount',[0,m.height-m.head+.36,0],'fixed',Y,Z)
    anchor('ladder','support',[0,m.height-m.head-.32,0],'fixed',Z,Y)
    box('foot',[0,.45,0],[.4,.9,.4]);box('post',[0,(.9+m.height-m.head)/2,0],[.15,m.height-m.head-.9,.15]);box('head',[0,m.height-m.head/2,0],[.46,m.head,.46])
    access(.6,.8)
  },
  latticeLamp(m,s,{anchor,contact,box,access}) {
    const f=lampFrame(m),r=m.reach*SQRT1_2
    for (const i of signs) for (const j of signs) {
      contact('foot.'+i+'.'+j,[i*.5,0,j*.5],'fixed',.06)
      anchor('light.'+(i>0?'right':'left')+(j>0?'Front':'Back'),'mount',[i*r,f.arm[0]-.58,j*r],'fixed',[0,-1,0],Z)
      box('lamp.'+i+'.'+j,[i*r,f.arm[0]+.35,j*r],[.7,2.1,.7])
    }
    box('plinth',[0,m.plinth/2,0],[1.32,m.plinth,1.32]);box('foot',[0,(m.plinth+f.neck)/2,0],[1.2,f.neck-m.plinth,1.2])
    box('mast',[0,(f.neck+m.height)/2,0],[.9,m.height-f.neck,.9])
    access(1,1.4)
  },
  deskLamp(m,s,{anchor,contact,box,access}) {
    for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*.05,0,j*.05],'fixed',.015)
    anchor('light','mount',[0,m.height-.21,0],'fixed',[0,-1,0],Z);anchor('stem','hand',[0,m.height*.35,0],'fixed',Z,Y)
    box('stem',[0,(m.height-.27)/2,0],[.16,m.height-.27,.16]);box('shade',[0,m.height-.135,0],[m.width,.27,m.depth])
    access(.5,.6)
  },
}
export function pose(plan,state,api) {
  if (!Object.hasOwn(poses,plan.kind)) throw new RangeError('Unknown lamp '+plan.kind)
  poses[plan.kind](plan.measures,state,api)
}
