// Benthic animal forms for the shallow coral garden. Both bodies keep a
// low, continuous contact surface and add their silhouette detail by range.
const pi=Math.PI
const mix=(a,b,t)=>({kind:a.kind,thin:a.thin+(b.thin-a.thin)*t,
  a:a.a.clone().lerp(b.a,t),b:a.b.clone().lerp(b.b,t)})

// Knobs and forked papillae are built in the local tangent frame.
// Bury the socket under the coarse shell as well as the fine one.
function bump(b,{vec,turn},origin,p,n,width,length,root,tip,level,sides,rings,lean=0){
  const u=vec(1,0,0)
  if(Math.abs(n.x)>.92)u.set(0,0,1)
  u.addScaledVector(n,-u.dot(n)).normalize()
  const v=vec().crossVectors(n,u)
  const axis=n.clone().addScaledVector(u,lean).normalize()
  let prev
  for(const [t,r,c] of rings){
    const row=[],mat=mix(root,tip,c)
    for(let i=0;i<sides;i++){
      const a=turn*i/sides
      const ray=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
      const q=p.clone().addScaledVector(ray,r*width).addScaledVector(axis,t*length)
      const normal=ray.addScaledVector(n,.46+Math.max(0,t)**3).normalize()
      row.push(b.point(q,normal,mat,Math.max(0,t),Math.sin(a),.78+.23*c,origin,level,-.2))
    }
    if(prev)for(let i=0;i<sides;i++){
      const j=(i+1)%sides
      b.triangle(prev[i],prev[j],row[i],level)
      b.triangle(prev[j],row[j],row[i],level)
    }
    prev=row
  }
  const cap=b.point(p.clone().addScaledVector(axis,length),axis,tip,1,0,1.08,origin,level,-.2)
  for(let i=0;i<sides;i++)b.triangle(prev[i],prev[(i+1)%sides],cap,level)
}
const short=[[-.46,1.16,.08]]
const bead=[[-.32,1,0],[.64,.76,.93]]
const collar=[[-.52,1.21,.04],[.44,.68,.94]]
const ridged=[[-.27,1.34,.04],[.09,1,.32],[.27,.81,.9],[.75,.43,1],[.94,.18,.98]]
const spine=[[-.38,1.2,.03],[.11,.94,.13],[.37,.68,.39],[.7,.39,.68],[.91,.16,.9]]

function seaStar(b,rng,h,variant,compact,macro){
  const {vec,turn,paint,leaf}=h,origin=vec()
  const phase=(rng()-.5)*.24+variant*.065,shift=turn*rng()
  const flesh=paint([0xc93820,0xd95623,0xcc3b3e][variant],0xf47c2e,.28,leaf)
  const apricot=paint(0xff9a47,0xffbb60,.32,leaf)
  const shade=paint(0x751337,0xab381a,.24,leaf)
  const ivory=paint(0xffedc1,0xffce88,.37,leaf)
  const horn=paint(0x291329,0x461825,.14,leaf)
  const armAt=a=>.5+.5*Math.cos(5*(a-phase))
  function surface(r,a){
    const arm=armAt(a)
    const rim=(.061+.109*arm**1.36)*(1+.064*Math.sin(3*a+shift)+.042*Math.cos(2*a-shift))
    const rho=r*(.084+(rim-.084)*(.66+.34*r))
    const theta=a+r*r*(.074*Math.sin(2*a+shift)+.03*Math.sin(4*a-shift))
    const wave=Math.sin(pi*r)*Math.min(1,4*r)**2
    const y=.0006+.047*(1-r*r)+(.012*arm-.006*(1-arm)**2)*wave+
      .0028*r**4*arm+.0015*wave*Math.cos(10*(a-phase))
    return vec(rho*Math.cos(theta),y,rho*Math.sin(theta))
  }
  function normal(r,a){
    if(!r)return vec(0,1,0)
    const e=.001
    const u=surface(r,a+e).sub(surface(r,a-e))
    const v=surface(Math.min(1,r+e),a).sub(surface(Math.max(0,r-e),a))
    return u.cross(v).normalize()
  }
  function skin(r,a,level){
    const p=surface(r,a),n=normal(r,a),arm=armAt(a)
    const stripe=.5+.5*Math.cos(10*(a-phase)+.37*Math.sin(15*r))
    const grain=Math.cos(37*a+Math.sin(7*a+shift))*Math.sin(43*r+3*Math.sin(a*4))
    const tint=mix(flesh,apricot,.08+.47*arm+.22*stripe*arm)
    const c=mix(tint,shade,.44*(1-arm)**2+.36*r**6)
    const mat=mix(flesh,mix(c,ivory,.4*(1-stripe)*r**2+.23*Math.max(0,grain)**3),Math.min(1,r*4))
    const light=(.81+.21*n.y+.097*grain)*(1-.32*r**8)
    return b.point(p,n,mat,.49+.5*r,Math.cos(a),light,origin,level,-.2)
  }
  function shell(sides,bands,layer,emit){
    const center=skin(0,phase,layer)
    let prev
    for(const r of bands){
      const row=Array.from({length:sides},(_,i)=>skin(r,phase+i*turn/sides,layer))
      for(let i=0;i<sides;i++){
        const j=(i+1)%sides
        if(!prev)emit(center,row[j],row[i])
        else{
          emit(prev[i],prev[j],row[i])
          emit(prev[j],row[j],row[i])
        }
      }
      prev=row
    }
    if(layer!==2)return
    const edge=Array.from({length:sides},(_,i)=>{
      const a=phase+i*turn/sides,p=surface(1,a)
      const tangent=surface(1,a+.001).sub(surface(1,a-.001))
      const n=vec(tangent.z,0,-tangent.x).normalize()
      return b.point(vec(p.x,-.0009,p.z),n,shade,.5,Math.cos(a),.53,origin,2,-.2)
    })
    for(let i=0;i<sides;i++){
      const j=(i+1)%sides
      emit(prev[i],prev[j],edge[i])
      emit(prev[j],edge[j],edge[i])
    }
  }
  const face=level=>(i,j,k)=>b.triangle(i,j,k,level)
  if(compact){
    shell(20,[1],0,face(0))
    for(let i=0;i<5;i++){
      const a=phase+i*turn/5
      // Match the straight slope of the compact silhouette.
      const p=surface(.44,a)
      p.y=.028
      bump(b,h,origin,p,vec(0,1,0),.011,.019,horn,horn,0,5,short)
    }
    return
  }
  shell(25,[.51,1],0,b.coarseTriangle)
  const bands=macro?Array.from({length:16},(_,i)=>(i+1)/16):[.22,.44,.69,.88,1]
  shell(macro?100:50,bands,2,face(2))
  for(let i=0;i<5;i++){
    const a=phase+i*turn/5
    // A dark central pentagon continues into the ridge of each arm.
    for(const [r,w,y] of [[.244,.012,.019],[.508,.009,.017],[.76,.0064,.012]]){
      const dir=a+.023*Math.sin(i+shift+13*r)
      bump(b,h,origin,surface(r,dir),normal(r,dir),w*(.91+.14*rng()),y,apricot,horn,1,
        macro?10:5,macro?ridged:collar,.08*Math.sin(a))
    }
    for(const side of [-1,1]){
      const count=macro?12:2
      for(let j=0;j<count;j++){
        const r=macro?.33+j*.05:.42+j*.23
        const dir=a+side*(.21+.047*Math.sin(6*r+i)+.021*Math.sin(j*3.1))
        const size=(1.15-.6*r)*(macro?.0026+.0017*rng():.0051)
        bump(b,h,origin,surface(r,dir),normal(r,dir),size,size*.93,apricot,ivory,2,macro?7:5,bead)
      }
    }
  }
}

function seaCucumber(b,rng,h,variant,compact,macro){
  const {vec,turn,paint,leaf}=h,origin=vec()
  const phase=rng()*turn,arch=[-.034,.039,-.05][variant]
  const orange=paint([0xc0321e,0xd53226,0xa12733][variant],0xf34c21,.31,leaf)
  const ochre=paint(0xff9f42,0xf6af53,.32,leaf)
  const russet=paint(0x711727,0x952926,.22,leaf)
  const apricot=paint(0xffd685,0xffcb71,.4,leaf)
  const plum=paint(0x4a1427,0x772619,.22,leaf)
  const center=s=>arch*Math.sin(pi*s)+.0065*Math.sin(turn*s+phase)
  const radius=s=>Math.sin(pi*s)**.31
  function at(s,a){
    // Wide ventral sole, narrower ridged dorsal surface. Rounded, blunt
    // ends keep the papillae and oral crown on the animal at grazing angles.
    const r=radius(s),v=Math.sin(a),lobe=.5+.5*Math.cos(8*a+.52*Math.sin(16*s+phase))
    const fold=Math.cos(47*s+phase+2*Math.cos(a))+.46*Math.cos(90*s+3*a)
    const out=r*(1+.055*lobe+.042*fold)
    const y=.041*out*(1+v)*(1+.033*Math.sin(14*s+phase))
    return vec(.397*(s-.5),y-.001,center(s)+.058*out*Math.cos(a)*(1-.18*v))
  }
  function normal(s,a){
    const e=.0005
    const u=at(s+e,a).sub(at(s-e,a)),v=at(s,a+e).sub(at(s,a-e))
    return u.cross(v).normalize()
  }
  function skin(s,a,level){
    const p=at(s,a),n=normal(s,a)
    const band=.5+.5*Math.sin(47*s+phase+1.6*Math.cos(3*a))
    const groove=.5+.5*Math.cos(8*a+.52*Math.sin(16*s+phase))
    const salt=.5+.5*Math.sin(131*s+6*Math.cos(6*a+phase))*Math.sin(17*a+5*s)
    const back=Math.max(0,Math.sin(a))
    const tint=mix(orange,ochre,.034+.16*groove+.066*band+.13*salt)
    const c=mix(tint,russet,.45*(1-groove)+.34*(1-band)+.18*(1-back))
    const mat=salt>.8?mix(c,apricot,(salt-.8)*2.1):mix(c,plum,.12*(1-salt))
    const light=(.69+.38*Math.min(1,p.y*21))*(.9+.17*groove+.14*band)
    return b.point(p,n,mat,s,Math.cos(a),light,origin,level,-.2)
  }
  function body(count,sides,level,emit){
    let prev
    for(let i=0;i<count;i++){
      const s=.008+.984*(.5-.5*Math.cos(pi*i/(count-1)))
      const row=Array.from({length:sides},(_,j)=>skin(s,turn*j/sides,level))
      if(prev)for(let j=0;j<sides;j++){
        const k=(j+1)%sides
        emit(prev[j],row[j],prev[k])
        emit(prev[k],row[j],row[k])
      }
      if(!prev||i===count-1){
        const d=prev?1:-1
        const tip=b.point(vec(d*.2,.041*radius(s),center(s)),vec(d,0,0),plum,s,0,.59,origin,level,-.2)
        for(let j=0;j<sides;j++)emit(tip,row[j],row[(j+1)%sides])
      }
      prev=row
    }
  }
  const face=level=>(i,j,k)=>b.triangle(i,j,k,level)
  if(compact){
    body(5,4,0,face(0))
    for(const s of [.34,.65])bump(b,h,origin,at(s,pi/2),vec(0,1,0),.018,.021,orange,ochre,0,4,short)
    return
  }
  body(6,8,0,b.coarseTriangle)
  body(macro?48:18,macro?36:18,2,face(2))

  // Stagger the five rows. Larger spikes split into little tufts along
  // the shoulders. The secondary spikes disappear with the near mesh.
  for(let row=0;row<5;row++){
    const count=row%2?6:7
    for(let i=0;i<count;i++){
      const s=.127+.745*(i+(row%2)*.49)/6+.023*(rng()-.5)
      const a=pi*(.068+row*.216)+.145*(rng()-.5)
      const p=at(s,a),n=normal(s,a)
      const w=.0095+.0045*rng(),y=(.016+.007*rng())*(row===2?1.15:1)
      const color=mix(orange,ochre,.24+.53*Math.cos(i+row+phase)**2)
      const angle=.43*(rng()-.5)
      bump(b,h,origin,p,n,w,y,mix(orange,russet,.47),color,1,macro?8:6,macro?spine:short,angle)
      for(const side of [-1,1]){
        const u=s+.021*side,v=a+.067*Math.sin(i+row+side)
        bump(b,h,origin,at(u,v),normal(u,v),w*.52,y*.63,orange,(i+row)%5?color:ochre,2,
          macro?6:4,macro?collar:short,side*.37)
      }
    }
  }
  // Feeding tentacles are tucked into the oral end close to the sand.
  const count=macro?12:5
  for(let i=0;i<count;i++){
    const a=pi*(.075+.85*i/(count-1)),p=at(.991,a)
    const axis=vec(1,.21*Math.sin(a),.84*Math.cos(a)).normalize()
    bump(b,h,origin,p,axis,.0034,.018+.003*Math.sin(4*a),russet,apricot,1,
      macro?6:5,macro?collar:short,.29*Math.cos(a))
  }
}

export function bottomShape(kind,b,rng,h,variant,compact,macro=false){
  if(kind==='seaStar')seaStar(b,rng,h,variant,compact,macro)
  else if(kind==='seaCucumber')seaCucumber(b,rng,h,variant,compact,macro)
  else throw new RangeError(`Unknown reef-bottom form: ${kind}`)
}
