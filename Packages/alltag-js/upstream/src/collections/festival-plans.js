import { X, Y, Z, O, hinge, compose } from '../math.js'
import { tubMeasures, tubPose } from '../cooperage-plans.js'

const signs=[-1,1]
const candle={color:0xffbc70,strength:1}
const paper={...candle,radius:.125,half:.112,drop:.217,strength:.6}
export const specs={
  poleLantern:{family:'street',size:[.168,2.28,.168],state:{light:1},
    measures:{...candle,height:2.28,head:.57,radius:.075,flame:[0,1.975,0]}},
  paperLantern:{family:'street',size:[.615,1.224,.255],state:{light:1},
    measures:{...paper,stick:[-.345,0,0],hook:[.125,1.21,0]}},
  lanternString:{family:'street',size:[5.84,3.215,.8],state:{light:1},
    measures:{...paper,span:5,height:3.03,sag:.48,count:7}},
  pennantGarland:{family:'street',size:[5.44,3.015,.80],state:{wind:.38},
    measures:{span:4.6,height:2.83,sag:.34,count:13,width:.20,length:.30}},
  festivalFlag:{family:'street',size:[1.36,3.805,1.161],state:{wind:.42},
    measures:{height:3.62,width:1.05,length:1.95,staff:-.073,hoist:[0,3.53,.08]}},
  festivalCart:{family:'street',size:[1.708,2.88,4.927],state:{roll:0,turn:.5,lift:0},
    measures:{rear:.50,front:.40,track:.70,tyre:.066,axles:[-.985,.985],lock:.36,pin:[0,.445,1.427],
      bar:1.95,shoe:.052,bed:[1.04,3],floor:.928,eave:2.49,rise:.39,roof:[.634,1.46]}},
  festivalTub:{family:'street',size:[1.112,1.86,.90],
    measures:{...tubMeasures,tie:.745,crown:1.86}},
}

// For equal loads at equal horizontal intervals the slope changes by the
// same amount at each knot. Cord weight adds a smooth sag between knots.
export function linePoint(m,u,out=[]) {
  const count=m.count+1,t=u*count,local=t-Math.floor(t)
  const sag=4*m.sag*(t*(count-t)-.88*local*(1-local))/(count*count)
  out[0]=m.span*(u-.5)
  out[1]=m.height-sag
  out[2]=.066
  return out
}
export const hooks=m=>m.hook?[m.hook]:Array.from({length:m.count},(_,i)=>linePoint(m,(i+1)/(m.count+1)))
export const paperCentre=(m,hook)=>[hook[0],hook[1]-m.drop,hook[2]]

// The host supplies a wind value. At the hoist the cloth stays sewn to
// its support. A free strip takes an arc in +Z, then gathers in folds.
const {sin,cos,abs,PI}=Math
export function clothPoint(m,i,u,v,wind,out=[]) {
  const d=m.length*v
  if(m.count){
    const t=(i+1)/(m.count+1)+(u-.5)*m.width*(1-.985*v)/m.span
    linePoint(m,t,out)
    const phase=i*4.27+wind*3.4
    const a=wind*(.88+.23*sin(phase)+.29*v)+.12*sin(phase+v*4)+.09*(u-.5)*(1-v)
    out[0]+=.012*v*v*sin(phase+v*3)
    out[1]-=d*cos(a)
    out[2]+=d*sin(a)+.008*sin(PI*v)*sin(u*8+phase)
  } else {
    const f=1-Math.exp(-11*v),bend=wind*.96*v,a=.24*wind+bend/2
    const reach=d*(bend<1e-5?1:sin(bend/2)/(bend/2))
    const roll=sin(8*PI*u+1.6*v+wind*2.7+.3*sin(7*v))
    const ridge=.031*roll+.009*sin(18*PI*u-3*v)+.014*cos(4*PI*u-v)
    const billow=.033*wind*sin(12*v+3*u-4*wind)
    const fold=f*(ridge+billow)
    out[0]=m.width*(u-.5)*(1-.124*f)+.07*v*wind+.016*f*sin(9*v+wind)
    out[1]=m.hoist[1]-reach*cos(a)+fold*sin(a+bend/2)
    out[2]=m.hoist[2]+reach*sin(a)+fold*cos(a+bend/2)
  }
  return out
}
export const hem=u=>1-.147*(1-abs(2*u-1))

function flags(m,{wind},api) {
  const {rigs,anchor,box,contact,access}=api
  rigs.cloth=rigs.fixed
  if(m.count){
    posts(m,api)
    for(let i=0;i<m.count;i++){
      const p=clothPoint(m,i,.5,0,wind),q=clothPoint(m,i,.5,1,wind)
      anchor('seam.'+i,'mount',p,'fixed',X,Y)
      anchor('tip.'+i,'edge',q,'cloth')
      box('pennant.'+i,p.map((x,k)=>(x+q[k])*.5),[m.width+.03,p[1]-q[1]+.09,abs(p[2]-q[2])+.084],'cloth')
    }
    return
  }
  const h=m.height,z=m.staff
  for(const s of signs) {
    contact('sole.x.'+s,[.38*s,0,z],'fixed',.036)
    contact('sole.z.'+s,[0,0,z+.36*s],'fixed',.036)
    anchor('tip.'+s,'edge',clothPoint(m,0,s<0?0:1,1,wind),'cloth')
  }
  anchor('hoist','mount',m.hoist,'fixed',X,Y)
  anchor('foot','edge',clothPoint(m,0,.5,hem(.5),wind),'cloth')
  box('foot',[0,.045,z],[.84,.09,.8])
  box('staff',[0,(h+.185)*.5,z],[.116,h+.185,.116])
  box('arm',[0,h,.08],[1.36,.1,.104])
  const low=clothPoint(m,0,0,1,wind)
  box('flag',[0,(m.hoist[1]+low[1])/2,(m.hoist[2]+low[2])/2],
    [m.width+.08,m.hoist[1]-low[1]+.13,abs(low[2]-m.hoist[2])+.18],'cloth')
  access(.55,1.36)
}

// The anchor already includes the caller's frame. All flame records remain
// available at zero strength so a host can reuse the same lights.
function flame(api,id,p,m,light) {
  const {anchor,result}=api
  anchor(id,'mount',p,'fixed',Y,Z)
  result.flames.push({id,position:result.anchors.at(-1).position.slice(),color:m.color,strength:m.strength*light})
}
function posts(m,{anchor,contact,box,access}) {
  for(const s of signs){
    const x=s*m.span/2
    for(const k of signs){
      contact('sole.x.'+s+'.'+k,[x+.38*k,0,0],'fixed',.036)
      contact('sole.z.'+s+'.'+k,[x,0,.36*k],'fixed',.036)
    }
    anchor('tie.'+s,'mount',[x,m.height,.066],'fixed',X,Y)
    box('foot.'+s,[x,.054,0],[.84,.108,.80])
    box('post.'+s,[x,(m.height+.185)/2,0],[.117,m.height+.185,.117])
  }
  access(.55,m.span)
}

function festivalCart(m,{turn,roll,lift},{rigs,anchor,box,contact,surface,spaces,result}) {
  const [rear,front]=m.axles,[width,length]=m.bed
  const steer=(turn*2-1)*m.lock,curvature=Math.tan(steer)/(front-rear)
  rigs.steer=hinge(Y,steer,[0,0,front])
  result.travel=roll*2*PI*m.rear
  result.turnRadius=steer?1/curvature:null
  // The axle turns as a unit. The four tyres each trace a different
  // radius about the common centre on the extended rear axle.
  for(const [name,z,r,rig] of [['rear',rear,m.rear,'fixed'],['front',front,m.front,'steer']]){
    anchor(name+'.axle','joint',[0,r,z],rig,X,Y)
    box(name+'.axle',[0,r,z],[2*m.track,.12,.13],rig)
    for(const s of signs){
      const x=m.track*s,id=name+'.'+s
      const ratio=(name==='rear'?1:1/cos(steer))-curvature*x
      rigs[id]=compose(rigs[rig],hinge(X,result.travel*ratio/r,O,[x,r,z]))
      anchor(id+'.hub','joint',O,id,[s,0,0],Y)
      contact(id,[x,0,z],rig,m.tyre/2)
      box(id,[x,r,z],[.2,2*r,2*r],rig)
    }
  }
  const low=Math.asin((m.shoe-m.pin[1])/m.bar),tilt=low+(.426-low)*lift
  rigs.bar=compose(rigs.steer,hinge(X,-tilt,O,m.pin))
  anchor('pin','joint',m.pin,'steer',X,Y)
  anchor('drawbar','hand',[0,0,m.bar],'bar')
  for(const s of signs)anchor('grip.'+s,'hand',[.215*s,0,m.bar],'bar',X,Y)
  contact('shoe',[0,m.pin[1]+m.bar*sin(tilt)-m.shoe,m.pin[2]+m.bar*cos(tilt)],'steer',.032,lift===0)
  box('shaft',[0,0,m.bar/2],[.097,.097,m.bar],'bar')
  box('handle',[0,0,m.bar],[.71,.105,.105],'bar')
  box('draw',[0,.38,m.bar+.37],[1,.95,.73],'bar',spaces)
  anchor('bed','cargo',[0,m.floor,0],'fixed',Y,Z)
  anchor('ridge','mount',[0,m.eave+m.rise-.05,0],'fixed',Y,Z)
  surface('bed',[0,m.floor,0],[width-.15,length-.09])
  box('bed',[0,m.floor-.096,0],[width,.192,length])
  for(const s of signs) {
    box('rail.'+s,[s*.519,m.floor+.22,0],[.1,.44,length])
    for(const i of [-1,0,1])box('stanchion.'+s+'.'+i,[s*.536,(m.floor+m.eave)/2,i*1.41],[.18,m.eave-m.floor,.08])
  }
  box('canopy',[0,m.eave+.1,0],[1.31,.61,3.04])
}

const poses={
  poleLantern(m,s,api) {
    const {rigs,anchor,box,contact,access,result}=api
    rigs.lit=rigs.fixed
    result.flames=[]
    contact('heel',O,'fixed',.019)
    anchor('grip','hand',[0,.83,0],'fixed',Y,Z)
    anchor('upper','hand',[0,1.34,0],'fixed',Y,Z)
    flame(api,'flame',m.flame,m,s.light)
    box('pole',[0,.88,0],[.05,1.76,.05])
    box('head',[0,m.height-m.head*.5,0],[.18,m.head,.18])
    access(.45,.52)
  },
  paperLantern:paperPose,lanternString:paperPose,
  pennantGarland:flags,festivalFlag:flags,festivalCart,
  festivalTub(m,s,api) {
    tubPose(m,s,api,'bundle')
    api.anchor('tie','mount',[0,m.tie,0],'fixed',Y,Z)
    api.box('boughs',[0,(m.crown+m.height)/2,0],[1.16,m.crown-m.height,.94])
  },
}
function paperPose(m,s,api) {
  const {rigs,anchor,box,contact,access,result}=api
  rigs.lit=rigs.fixed
  rigs.shade=rigs.fixed
  result.flames=[]
  if(m.hook){
    contact('heel',m.stick,'fixed',.016)
    anchor('grip','hand',[-.327,.266,0],'fixed',Y,Z)
    box('stick',[-.304,.55,0],[.125,1.1,.04])
    box('bow',[-.071,1.118,0],[.46,.234,.04])
    access(.58,.68)
  } else {
    posts(m,api)
    box('line',[0,m.height-m.sag/2,.066],[m.span,m.sag+.012,.018])
  }
  hooks(m).forEach((hook,i)=>{
    const [x,y,z]=paperCentre(m,hook),key=m.hook?'':'.'+i
    anchor('hook'+key,'mount',hook,'fixed',Y,Z)
    flame(api,'flame'+key,[x,y,z],m,s.light)
    box('lantern'+key,[x,y,z],[2*m.radius,.29,2*m.radius])
  })
}

export function pose(plan,state,api) {
  poses[plan.kind](plan.measures,state,api)
  return api.result
}
