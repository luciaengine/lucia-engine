import { clamp, signs, stations, cedar, walnut, ash, iron, brass, canvas, moss, granite } from './frame.js'

function slats(f,l,d,y,n,color,prefix='seat') {
  const pitch=d/n
  for(let i=0;i<n;i++)f.box(prefix+'-slat',[0,y-.021,(i+.5)*pitch-d/2],[l,.042,pitch-.009],color)
}

export function table(f,o) {
  const l=f.L,d=clamp(o.width??.89,.55,1.5), y=f.levels(l,d).base+clamp(o.height??.76,.55,1.15)
  const framing=o.frame==='iron'?iron:walnut, mat=o.frame==='iron'?'metal':'wood'
  const k=Math.min(.27,l*.18), dx=l/2-k
  const stationsX=stations(-dx,dx,Math.max(1,Math.ceil(dx*2/2.1)))
  for(const x of stationsX){
    const run=d/2-.078
    for(const dir of signs){
      const xx=x+dir*.041,zz=dir*run
      f.beam('splayed-leg',[xx,f.foot(xx,zz,.02),zz],[xx,y-.068,-zz*.7],.093,.079,framing,mat)
    }
    f.beam('table-bearer',[x,y-.079,-d/2+.028],[x,y-.079,d/2-.028],.084,.111,framing,mat)
  }
  f.box('stretcher',[0,y-.35,0],[2*dx+.15,.098,.072],framing,mat)
  for(const dir of signs)f.box('apron',[0,y-.086,dir*(d/2-.08)],[2*dx+.05,.092,.047],cedar)
  slats(f,l,d,y,Math.round(d/.118),ash,'table')
  f.deck('tabletop',0,y,0,l,d)
  f.plan.width=d
}

export function bench(f,o) {
  const l=f.L,d=clamp(o.width??.49,.37,.76),y=f.levels(l,d).base+clamp(o.height??.45,.32,.65)
  const dx=l/2-Math.min(.22,l*.19), back=o.back!==false, arm=o.arms!==false
  const ironwork=o.frame!=='wood', mat=ironwork?'metal':'wood', color=ironwork?iron:walnut
  for(const x of stations(-dx,dx,Math.max(1,Math.ceil(dx*2/1.6)))){
    for(const dir of signs){
      const z=dir*(d/2-.05),h=f.foot(x,z,.017)
      f.beam('leg',[x,h,z],[x,y-.052,z*.84],.062,.064,color,mat)
      if(!f.low)f.box('foot',[x,h+.019,z],[.09,.038,.113],color,mat)
    }
    f.beam('seat-bearer',[x,y-.07,-d/2],[x,y-.07,d/2],.067,.069,color,mat)
    if(back)f.beam('back-stile',[x,y-.075,-d/2+.014],[x,y+.497,-d/2-.112],.057,.05,color,mat)
    if(arm && Math.abs(Math.abs(x)-dx)<.001){
      f.box('arm-post',[x,y+.073,d/2-.087],[.049,.298,.05],color,mat)
      f.beam('arm-rest',[x,y+.222,-d/2-.058],[x,y+.222,d/2],.046,.078,ash)
      if(!back)f.box('arm-post',[x,y+.073,-d/2+.04],[.049,.298,.05],color,mat)
    }
  }
  f.box('seat-tie',[0,y-.106,0],[2*dx+.07,.067,.047],color,mat)
  slats(f,l,d,y,Math.round(d/.082),cedar)
  if(back)for(const h of [.142,.27,.398])f.box('backrest',[0,y+h,-d/2+.048-h*.22],[l,.115,.041],ash)
  f.deck('seat',0,y,0,l,d)
  f.plan.width=d+.24
}

export function parasol(f,o) {
  const r=f.L/2,n=Math.round(clamp(o.ribs??10,6,16)), y=f.levels(.62,.62).base
  const h=y+clamp(o.height??2.3,1.75,3.8), rise=clamp(o.rise??.68,.22,1.2)
  const tone=o.fabric==='sage'?moss:o.fabric==='rust'?0xb65032:0xd9b57a
  f.tube('stone-base',[[0,f.foot(0,0,.03),0],[0,y+.105,0]],.315,granite,'stone',f.low?10:28,.29)
  f.tube('socket',[[0,y+.082,0],[0,y+.33,0]],.063,iron)
  f.tube('pole',[[0,y+.24,0],[0,h+rise+.12,0]],.035,walnut,'wood')
  f.tube('runner',[[0,h-.3,0],[0,h-.19,0]],.068,brass)
  const p=(a,t)=>[r*t*Math.cos(a),h+rise*(1-.59*t-.41*t*t),r*t*Math.sin(a)]
  for(let k=0;k<n;k++){
    const a=2*Math.PI*k/n,b=2*Math.PI*(k+1)/n,C=k%2 && o.stripes!==false?canvas:tone
    const times=stations(.02,1,f.low?2:6)
    f.tube('rib',times.map(t=>p(a,t)),.016,ash,'wood',6)
    f.tube('strut',[[.047*Math.cos(a),h-.23,.047*Math.sin(a)],p(a,.52)],.014,ash,'wood',6)
    const faces=[]
    for(let i=1;i<times.length;i++){
      const lo=times[i-1],hi=times[i]
      faces.push([p(a,lo),p(a,hi),p(b,hi),p(b,lo)])
    }
    f.sheet('gore',faces,C)
    const left=p(a,1),right=p(b,1)
    const trim=t=>left.map((v,j)=>j===1?h-.064-.082*Math.sin(t*Math.PI):v+(right[j]-v)*t)
    const seam=stations(0,1,f.low?2:8).map(trim)
    if(o.valance!==false){
      const flap=[]
      for(let j=1;j<seam.length;j++){
        const s=seam[j-1],t=seam[j]
        flap.push([[s[0],h,s[2]],s,t,[t[0],h,t[2]]])
      }
      f.sheet('scallop',flap,C)
      if(!f.low)f.tube('binding',seam,.007,canvas,'fabric',5)
    }
  }
  f.tube('cap',[[0,h+rise-.063,0],[0,h+rise+.04,0]],.097,brass,'metal',12,.037)
  f.plan.width=2*r
}

function cushion(f,x,y,z,l,h,w,c) {
  const r=Math.min(l,w,h)*.18
  const ring=(yy,d)=>[[-1,-1],[1,-1],[1,1],[-1,1]].flatMap(([i,j])=>{
    const a=[x+i*(l/2-r*1.6),yy,z+j*(w/2-d)],b=[x+i*(l/2-d),yy,z+j*(w/2-r*1.6)]
    return i===j?[b,a]:[a,b]
  })
  const loops=[ring(y,r*.66),ring(y+r,0),ring(y+h-r,0),ring(y+h,r*.66)]
  const faces=[loops[0],[...loops.at(-1)].reverse()]
  for(let j=1;j<loops.length;j++)for(let i=0;i<8;i++){
    const a=loops[j-1],b=loops[j],k=(i+1)%8
    faces.push([a[i],b[i],b[k],a[k]])
  }
  f.sheet('cushion',faces,c,'fabric',false)
  if(!f.low)f.tube('piping',[...loops[2],loops[2][0]],.004,canvas,'fabric',5)
}

export function lounge(f,o) {
  const d=clamp(o.width??.92,.74,1.45),l=f.L,n=Math.max(1,Math.round(l/.83))
  const y=f.levels(l,d).base+clamp(o.height??.39,.31,.59), tone=o.fabric==='sage'?0x668178:o.fabric==='rust'?0xad503d:0xd9c699
  const seats=stations(-l/2+.074,l/2-.074,n)
  const color=o.frame==='charcoal'?0x454239:walnut
  for(const x of seats) {
    for(const dir of signs)f.post('leg',x,dir*(d/2-.076),y-.235,.076,color,.023)
    f.beam('crosspiece',[x,y-.183,-d/2],[x,y-.183,d/2],.104,.082,color)
    if(o.back!==false)f.post('back-stile',x,-d/2+.052,y+.348,.067,color,.02)
  }
  for(const dir of signs)f.box('seat-rail',[0,y-.172,dir*(d/2-.044)],[l-.148,.123,.076],color)
  slats(f,l,d-.05,y-.101,Math.round(d/.11),cedar)
  if(o.back!==false)f.box('head-rail',[0,y+.298,-d/2+.06],[l,.102,.069],color)
  for(let i=0;i<n;i++){
    const x=-l/2+(i+.5)*l/n
    cushion(f,x,y-.107,.012,l/n-.024,.124,d-.051,tone)
    if(o.back!==false)cushion(f,x,y,-d/2+.168,l/n-.028,.385,.169,tone)
  }
  for(const dir of signs)f.connector(dir<0?'start':'end',[dir*l/2,y,0],[dir,0,0],d)
  f.deck('seat',0,y+.017,0,l,d)
  f.plan.width=d
}
