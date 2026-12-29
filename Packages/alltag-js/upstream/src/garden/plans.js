import { X,Y,Z,O, add,sub,mul,hinge,compose,unit,vector } from '../math.js'

export const workshopSpecs={
  hoe:{family:'garden',size:[.171,1.39,.166],tool:true,measures:{socket:.124,shaftRadius:.015}},
  shovel:{family:'garden',size:[.272,1.262,.12],tool:true,measures:{socket:.269,shaftRadius:.018}},
  broom:{family:'garden',size:[.406,1.441,.104],tool:true,measures:{socket:.119,shaftRadius:.014}},
  bucket:{family:'garden',size:[.318,.302,.303],state:{handle:.13,fill:0},measures:{pivot:[0,.247,0],capacity:11.5,radius:.114,topRadius:.146,base:.014,lip:.289}},
  hose:{family:'garden',size:[1.216,.048,.564],measures:{radius:.012}},
  hoseReel:{family:'garden',size:[.55,.55,.451],state:{turn:0},measures:{pivot:[0,.279,0],radius:.181}},
  stepLadder:{family:'garden',size:[.522,1.575,.93],state:{fold:0},measures:{length:1.55,angle:.287,pad:.018}},
  toolRack:{family:'garden',size:[1.24,.104,.157],measures:{spacing:.37,count:3}}
}
export function hosePlan(plan,path=[[-.6,.02,-.26],[-.35,.012,-.19],[.11,.012,-.23],
    [.46,.012,-.16],[.576,.012,.09],[.374,.012,.264],[.091,.02,.162]]) {
  if (!Array.isArray(path)||path.length<2||path.length>2048) throw new RangeError('Provide two to 2048 hose points')
  const points=path.map(p=>vector(p,'hose point'))
  let length=0
  for (let i=1;i<points.length;i++) {
    const diff=sub(points[i],points[i-1])
    const run=Math.hypot(...diff)
    if (run<.025) throw new RangeError('Hose points must be at least 25 mm apart')
    if (i>1) {
      const previous=unit(sub(points[i-1],points[i-2]))
      const turn=previous.reduce((sum,v,j)=>sum+v*diff[j]/run,0)
      if (turn<-.965) throw new RangeError('Hose bend is too tight')
    }
    length+=run
  }
  plan.measures.path=points
  plan.measures.length=length
  plan.size=[0,1,2].map(j=>{
    const v=points.map(p=>p[j])
    // Leave room for the brass fittings at either end as well as the hose wall.
    return Math.max(...v)-Math.min(...v)+.04
  })
}
export function workshopPose(plan,state,{rigs,anchor,contact,four,box,surface,access,spaces}) {
  const {kind,measures:m}=plan
  if (kind==='bucket') {
    rigs.handle=hinge(X,(1-state.handle)*2.68,m.pivot)
    anchor('grip','hand',[0,.429,0],'handle',X)
    anchor('pivot','joint',m.pivot,'fixed',X)
    anchor('mouth','fill',[0,.292,0],'fixed',Y,Z)
    for (const s of [-1,1]) {
      contact('edge.x.'+s,[s*.114,0,0])
      contact('edge.z.'+s,[0,0,s*.114])
    }
    box('pail',[0,.147,0],[.302,.294,.302])
    box('bail',[0,.416,0],[.21,.04,.031],'handle')
    box('swing',[0,.254,.096],[.34,.4,.226],'fixed',spaces)
  } else if (kind==='hose') {
    const path=m.path
    anchor('inlet','inlet',path[0],'fixed',unit(sub(path[0],path[1])))
    anchor('outlet','outlet',path.at(-1),'fixed',unit(sub(path.at(-1),path.at(-2))))
    path.forEach((p,i)=>{
      contact('hose.'+i,[p[0],p[1]-m.radius,p[2]],'fixed',m.radius,p[1]<=m.radius+.001)
      if (i) {
        const a=path[i-1]
        box('run.'+i,mul(add(a,p),.5),sub(a,p).map(v=>Math.abs(v)+.04))
      }
    })
  } else if (kind==='hoseReel') {
    rigs.drum=hinge(X,state.turn*Math.PI*2,m.pivot)
    four(.194,.178)
    anchor('handle','hand',[0,.533,-.135],'fixed',X)
    anchor('crank','hand',[.263,.396,0],'drum',X)
    anchor('outlet','outlet',[-.237,.279,0],'fixed',[-1,0,0])
    box('body',[0,.272,0],plan.size)
    box('crank',[.258,.397,0],[.126,.04,.04],'drum')
    box('wind',[.428,.297,0],[.4,.51,.51],'fixed',spaces)
  } else if (kind==='stepLadder') {
    const a=m.angle*(1-state.fold)+.026*state.fold,h=m.pad+m.length*Math.cos(a),d=m.length*Math.sin(a)
    for (const s of [-1,1]) {
      const rig=s>0?'stairs':'prop'
      const foldSign=s>0?1:-1,x=s>0?.232:.187
      rigs[rig]=hinge(X,-s*a,O,[0,h,0])
      for (const t of [-1,1]) {
        rigs[rig+'Foot.'+t]=compose(rigs[rig],hinge(X,foldSign*a,O,[t*x,-m.length,0]))
        contact('foot.'+s+'.'+t,[t*x,0,s*d])
      }
      box(rig,[0,-m.length*.5,0],[s>0?.512:.412,m.length,.042],rig)
    }
    anchor('hinge','joint',[0,h,0],'fixed',X)
    if (state.fold===0) {
      for (let i=1;i<=5;i++) surface('rung.'+i,[0,h-i*.262*Math.cos(a)+.012,i*.262*Math.sin(a)],[.44,.084])
    }
    access()
    box('sweep',[0,.81,0],[.56,1.64,.94],'fixed',spaces)
  } else if (kind==='toolRack') {
    for (let i=0;i<m.count;i++) anchor('hook.'+i,'mount',[(i-1)*m.spacing,.055,.113])
    for (const s of [-1,1]) {
      anchor('mount.'+s,'fastener',[.558*s,.05,0],'fixed',[0,0,-1])
      contact('lag.'+s,[.558*s,.05,0],'fixed',.009,plan.attachment?.mode==='mounted','wall',Y,Z)
    }
    box('rail',[0,.052,.076],plan.size)
    access()
  }
}
