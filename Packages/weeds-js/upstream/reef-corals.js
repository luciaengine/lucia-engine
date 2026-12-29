// Two overlapping tables share a flared holdfast. Branches start
// inside the plate and split into upright, pale-tipped corallites.
const mix=(a,b,t)=>({kind:a.kind,thin:a.thin+(b.thin-a.thin)*t,
  a:a.a.clone().lerp(b.a,t),b:a.b.clone().lerp(b.b,t)})

export function tableShape(b,rng,{vec,turn,paint,leaf},variant,compact,macro=false){
  const origin=vec(),up=vec(0,1,0),phase=rng()*turn
  const root=paint(0x592333,0x762c2b,.14,leaf)
  const base=paint([0xa63338,0x9b2b4d,0x95543b][variant],0xc6472a,.16,leaf)
  const tissue=paint([0xe25641,0xe24b71,0xf18033][variant],0xf48540,.21,leaf)
  const rim=paint([0xffaaa0,0xfe93b6,0xffbb60][variant],0xffb56e,.3,leaf)
  const tip=paint(0xffebce,0xffdea6,.37,leaf)
  const mouth=paint(0xab5157,0xbf603f,.18,leaf)
  const face=level=>(i,j,k)=>b.triangle(i,j,k,level)
  const put=(p,n,mat,t,edge,light,level)=>b.point(p,n,mat,t,edge,light,origin,level,-.2)
  function join(a,z,emit){
    for(let i=0;i<a.length;i++){
      const j=(i+1)%a.length
      emit(a[i],z[i],a[j])
      emit(a[j],z[i],z[j])
    }
  }
  function cap(row,p,emit){
    for(let i=0;i<row.length;i++)emit(p,row[i],row[(i+1)%row.length])
  }
  const main={x:.026,z:0,w:.231,d:.198,y:.148,tilt:.012,count:macro?66:34,reach:macro?.871:.807}
  const lower={x:-.113,z:-.056,w:.149,d:.123,y:.095,tilt:-.007,count:macro?16:8,reach:macro?.871:.686}
  const radial=a=>vec(Math.cos(a),0,Math.sin(a))
  function surface(table,a,t){
    const lobe=.086*Math.sin(5*a+phase)+.055*Math.sin(8*a-phase)+(macro?.033:.017)*Math.sin(13*a+.57*phase)
    const r=t*(1+lobe+.071*Math.sin(2*a+.94*phase))
    const rise=.019*t*t+.008*t*Math.sin(3*a+phase)+.045*t*lobe
    return vec(table.x+table.w*r*Math.cos(a),table.y+rise+table.tilt*r*Math.cos(a),table.z+table.d*r*Math.sin(a))
  }
  const sections=compact?[[0,.039],[.143,.085]]:[[0,.043],[.066,.023],[.144,.101]]
  let last
  const n=compact?4:macro?12:5
  for(const [y,w] of sections){
    const row=Array.from({length:n},(_,i)=>{
      const a=i*turn/n,dir=radial(a)
      const p=dir.clone().multiplyScalar(w*(1+.17*Math.sin(3*a+phase)))
      p.y=y-.003;p.x+=.014*Math.sin(y*24)
      return put(p,dir.addScaledVector(up,y>.05?-.47:.32).normalize(),y>.1?base:root,y*5,Math.cos(a),.77,0)
    })
    if(last)join(last,row,face(0))
    last=row
  }
  function plate(table,sides,bands,level,emit){
    const center=put(surface(table,0,0),up,base,0,0,.81,level)
    let prev
    for(const t of bands){
      const row=Array.from({length:sides},(_,i)=>{
        const a=i*turn/sides,p=surface(table,a,t)
        const normal=vec(-.23*t*Math.cos(a)-.11*Math.sin(6*a),1,-.28*t*Math.sin(a))
        if(t===1)normal.addScaledVector(radial(a),.97)
        normal.normalize()
        const mat=t>.95?rim:mix(base,tissue,t)
        const shade=macro?.72+.24*t+.071*Math.cos(7*a+phase):.45+.32*t+.16*Math.cos(7*a+phase)
        return put(p,normal,mat,t,Math.cos(a),shade,level)
      })
      if(prev)join(prev,row,emit)
      else cap(row,center,emit)
      prev=row
    }
    const edge=Array.from({length:sides},(_,i)=>{
      const a=i*turn/sides,p=surface(table,a,.979)
      p.y-=.014+.003*Math.cos(5*a+phase)
      return put(p,radial(a).addScaledVector(up,-.42).normalize(),tissue,.94,Math.cos(a),.84,level)
    })
    join(prev,edge,emit)
    const anchor=vec(table.x,table.y-.041,table.z)
    cap(edge,put(anchor,vec(0,-1,0),root,0,0,.64,level),emit)
  }
  if(compact){
    plate(main,10,[1],0,face(0))
    return
  }
  if(!macro){
    plate(main,12,[.6,1],0,b.coarseTriangle)
    plate(lower,7,[1],0,b.coarseTriangle)
  }
  plate(main,macro?54:24,macro?[.21,.43,.65,.81,.938,1]:[.54,1],2,face(2))
  plate(lower,macro?23:10,macro?[.43,.76,1]:[1],2,face(2))

  // The broad crown has one axial cup surrounded by shorter offsets.
  // Place by rank on a golden angle so trimming a tier leaves no rings.
  function shoot(start,dir,radius,height,level,bands,sides,tone){
    const emit=face(level),axis=dir.clone().multiplyScalar(.41).add(up).normalize()
    const u=vec(-dir.z,0,dir.x),v=axis.clone().cross(u)
    let prev
    for(const [t,r] of bands){
      const c=start.clone().addScaledVector(up,t*height).addScaledVector(dir,Math.max(0,t)*height*(.73-.32*t))
      const pigment=t>.45?tone:macro?tissue:base
      const mat=t>.96?(macro?tip:mix(tone,tip,.21)):pigment
      const row=Array.from({length:sides},(_,i)=>{
        const a=turn*i/sides
        const norm=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
        const p=c.clone().addScaledVector(norm,radius*r)
        // The broad three-sided foot sits flat inside the plate.
        if(t<0&&!macro)p.y=c.y
        const shade=macro?.76+.27*t:.48+.55*t
        return put(p,norm.addScaledVector(axis,.23+.39*t).normalize(),mat,Math.max(0,t),Math.cos(a),shade,level)
      })
      if(prev)join(prev,row,emit)
      prev=row
    }
    const end=start.clone().addScaledVector(up,height*.9).addScaledVector(dir,height*.41)
    cap(prev,put(end,axis,mouth,1,0,.72,level),emit)
  }
  // In the game mesh, group two or three cups on a shared foot and
  // keep every second main cup for the middle distance.
  const simple=[[-.16,1.43],[1,.61]]
  const full=[[-.3,1.29],[.43,.9],[.85,.56],[1,.59]]
  const offset=[[-.24,1],[.73,.65],[1,.61]]
  for(const table of [main,lower])for(let i=0;i<table.count;i++){
    const t=table.reach*Math.sqrt((i+.5)/table.count)
    const a=phase+i*2.399963+(rng()-.5)*.11
    const p=surface(table,a,t),dir=radial(a+(macro?.88:1.45)*(rng()-.5))
    const height=.022+.025*rng()+.009*(1-t)
    const width=(.011+.0065*rng())*(macro?1:1.75-.31*t)
    const tone=mix(tissue,rim,macro?.54+.39*rng():.11+.83*rng())
    const level=i%(macro?4:2)?2:1
    shoot(p,dir,width,height,level,macro?full:simple,macro?6:3,tone)
    for(let side=0;side<2;side++){
      const v=radial(a+(side?1:-1)*(1.04+.72*rng()))
      const start=p.clone().addScaledVector(v,width*(macro?.43:.61)).addScaledVector(up,height*(macro?.136:.055))
      if(macro)shoot(start,v,width*.6,height*.76,2,offset,4,tone)
      else if(!side||i%2===0){
        shoot(start,v,width*.79,height*(side?.84:.71),2,simple,3,mix(tone,tip,.3))
      }
    }
  }
}
