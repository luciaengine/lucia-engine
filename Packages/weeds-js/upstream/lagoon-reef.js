// Stylized reef forms for the shallow shelf and deeper algal beds.
const mix=(a,b,t)=>({kind:a.kind,thin:a.thin+(b.thin-a.thin)*t,
  a:a.a.clone().lerp(b.a,t),b:a.b.clone().lerp(b.b,t)})

function rose(b,rng,{vec,direction,turn,paint,leaf},variant,compact){
  const origin=vec(),phase=rng()*turn
  const root=paint(0x410a35,0x510e3c,.22,leaf)
  const ruby=paint(0xb10b51,0xc41a34,.32,leaf)
  const rose=paint(0xf53479,0xff4846,.48,leaf)
  const rim=paint(0xffafac,0xffc880,.52,leaf)
  // Place fluted sectors in a rising spiral. Each blade grows from a
  // single holdfast. Its pale lip is a final bend of the same surface.
  for(let i=0;i<(compact?5:9);i++){
    const level=compact||i<4?0:i<6?1:2
    const a=phase+i*2.399963+(rng()-.5)*.24
    const height=(.061+.0094*i)*(.975+.063*rng()+.012*variant)*(compact&&i===4?1.27:1)
    const radius=(.157-.0073*i)*(.89+.192*rng())*(compact?1.09:1)
    const arc=1.16+.189*rng()-.017*i
    const fold=turn*rng(),curl=(rng()-.5)*.62
    const rings=compact?[1]:level===0?[.68,.942,1]:[.589,.925,1]
    const sectors=compact?8:level===0?32:level===1?12:24
    const start=b.point(origin,vec(0,1,0),root,0,0,.38,origin,level,-.2)
    function blade(t,u){
      const scallop=.087*Math.sin(u*8.46+fold)+.042*Math.cos(13.2*u-fold)
      const theta=a+arc*u+curl*(1-t)*.58
      const spread=1-(.19+.064*Math.cos(fold))*u*u-.42*u**6
      const size=radius*t*spread*(1+scallop*t*t)*(.742+.258*t)
      const lip=Math.max(0,(t-.926)/.074)
      const p=direction(theta).multiplyScalar(size)
      p.y=height*t*spread*(1.62-.66*t+(.054+.111*t)*Math.sin(7.5*u+fold)
        +.047*Math.sin(13*u-fold)*t+.055*u-.048*lip*lip+.047*Math.sin(fold))
      return p
    }
    const rows=[]
    for(const t of rings){
      const row=[]
      for(let j=0;j<=sectors;j++){
        const u=j/sectors*2-1,p=blade(t,u)
        const n=vec().crossVectors(blade(t,u+.002).sub(blade(t,u-.002)),
          blade(t+.002,u).sub(blade(t-.002,u))).normalize()
        const shade=(.54+.57*t)*(.93+.141*Math.cos(fold+u*5.4)+.097*Math.cos(24*t+u))
        const body=t<.63?mix(root,ruby,t/.63):mix(ruby,rose,(t-.63)/.37)
        const mat=mix(body,rim,t===1?(compact?.12:.56+.176*Math.sin(7*u+fold)):0)
        row.push(b.point(p,n,mat,t,u,shade,origin,level,-.2))
      }
      rows.push(row)
    }
    function surface(rings,step,emit){
      let prev
      for(const row of rings){
        for(let j=step;j<row.length;j+=step){
          if(!prev)emit(start,row[j-step],row[j])
          else{emit(prev[j-step],prev[j],row[j-step]);emit(row[j-step],prev[j],row[j])}
        }
        prev=row
      }
    }
    if(!level&&!compact)surface([rows[0],rows[2]],4,b.coarseTriangle)
    surface(rows,1,(i,j,k)=>b.triangle(i,j,k,!level&&!compact?2:level))
  }
}

function coralWeed(b,rng,{vec,direction,across,turn,paint,leaf},variant,compact){
  const origin=vec(),phase=rng()*turn
  const root=paint(0x360e48,0x481241,.19,leaf)
  const stem=paint(0x7d1ca6,0xab1778,.33,leaf)
  const bloom=paint(0xbf5bfa,0xf75bc9,.49,leaf)
  const tip=paint(0xf8cfff,0xffcbbc,.56,leaf)
  for(let i=0;i<(compact?3:7);i++){
    const level=compact||i<3?0:i<5?1:2
    const phi=phase+i*2.399963+.3*rng(),out=direction(phi),side=across(out)
    const length=(i===0?.213:.134+.075*rng())*(.943+.045*variant)
    const lean=i===0?.08:.29+.093*i
    const wave=turn*rng(),roll=(rng()-.5)*.68
    const thick=.0091*(.9+.23*rng())*(compact?1.63:1)
    // Share an arc station between each opposing pair of pinnae. The
    // low-poly pass connects the same outer rails at every other station.
    function frond(at,axis,span,width,rank,wing=0){
      const primary=wing===0,coarse=!level&&!compact
      const steps=primary?(compact?3:level===1?4:8):(compact?1:level===1?2:4)
      const cols=compact||level===1?2:3
      const center=at.clone(),row=[]
      const base=primary?origin:at
      for(let j=0;j<=steps;j++){
        const t=j/steps,m=(j-.5)/steps
        const axisHere=axis.clone().addScaledVector(side,(primary?.26*Math.sin(6*m+wave):-.68*m*wing))
          .addScaledVector(out,primary?.34*m:.24*Math.sin(wave+4*m)).normalize()
        if(j)center.addScaledVector(axisHere,span/steps)
        const n=vec().crossVectors(axisHere,side).normalize()
        n.applyAxisAngle(axisHere,roll*t+.16*Math.cos(4*t+wave))
        const across=vec().crossVectors(n,axisHere).normalize()
        const w=width*(.907-.144*t)*(1-.26*t**7)*(j%2?.861:1.074)
        const s=primary?t:.41*rank+.59*t
        const tint=mix(s<.55?mix(root,stem,s/.55):mix(stem,bloom,(s-.55)/.45),tip,
          t===1 ? (compact ? .16 : .71) : compact ? .045*t : (j%2 ? .11 : .025)*t)
        const k=b.mark()
        for(let c=0;c<cols;c++){
          const e=cols===2?c*2-1:(c-1)*.92
          const v=cols===2?.18:c===1?1:-.54
          const p=center.clone().addScaledVector(across,e*w).addScaledVector(n,v*w)
          const normal=n.clone().multiplyScalar(cols===2?.89:v).addScaledVector(across,e)
            .addScaledVector(axisHere,j===steps?.85:.06).normalize()
          b.point(p,normal,tint,t,e,(.66+.48*s)*(1-.105*e*e)*(.94+.116*Math.cos(wave+wing)),origin,level,-.2,base)
        }
        row.push(center.clone())
        const band=coarse?2:level
        if(j){
          b.strip(k,cols,band)
          if(cols===3){
            b.triangle(k-1,k-3,k,band)
            b.triangle(k-1,k,k+2,band)
          }
        }
        if(!compact&&j===steps){
          const end=center.clone().addScaledVector(axisHere,.81*w)
          const cap=b.point(end,axisHere,tip,1,0,1.08,origin,level,-.2,base)
          b.triangle(k,k+1,cap,band)
          if(cols===3){
            b.triangle(k+1,k+2,cap,band)
            b.triangle(k+2,k,cap,band)
          }
        }
        if(coarse&&j>0&&!(j%2)){
          b.coarseTriangle(k-6,k-4,k)
          b.coarseTriangle(k,k-4,k+2)
        }
      }
      return row
    }
    const axis=out.clone().multiplyScalar(lean);axis.y=1
    const joints=frond(origin,axis.normalize(),length,thick,0)
    const count=compact||level===1?2:3
    for(let j=1;j<=count;j++)for(const wing of [-1,1]){
      const f=j/(count+1)+(wing>0?.045:-.034)
      const at=joints[Math.round(f*(joints.length-1))]
      const aim=axis.clone().addScaledVector(side,wing*(.76+.57*rng())).addScaledVector(out,.29*rng())
      const reach=length*(.69-.47*f)*(.77+.3*rng())
      frond(at,aim.normalize(),reach,thick*(compact?.92:.73),f,wing)
    }
  }
}

// A low branching red alga. A fork splits one tube into two along a
// shared saddle. The coarse tiers follow the same joints and tip pairs.
function antler(b,rng,{vec,direction,turn,paint,leaf},variant,compact){
  const origin=vec(),up=vec(0,1,0),phase=rng()*turn
  const root=paint(0x5a1438,0x561329,.2,leaf)
  const base=paint(0xb21a4d,0xc0223d,.26,leaf)
  const red=paint(0xf72e64,0xfb482c,.34,leaf)
  const edge=paint(0xff655f,0xff895d,.34,leaf)
  const ivory=paint(0xffcab3,0xffd793,.34,leaf)
  const levels=[root,base,red,edge]
  const scale=.96+variant*.032
  // Grow every axis with the same sequence of splits at every detail
  // level. Only the stand omits the last twigs on alternate axes.
  for(let i=0;i<(compact?4:6);i++){
    const angle=phase+2.38*i+.65*(rng()-.5)
    const radius=i===1?.027:.05+.021*rng()
    const crown=scale*(i===1?.174:.124+.047*rng())
    const queue=[{start:origin,angle,rank:0}]
    const level=compact||i<5?0:1,band=compact?0:level?1:2
    const short=compact&&i%2===1
    const sides=level?4:6,half=sides/2
    for(const job of queue){
      const {start,angle:a,rank}=job
      const end=direction(a).multiplyScalar(rank===0?radius:rank===1?.041+.018*rng():.02+.023*rng()).add(start)
      end.y=crown*([.34,.66,.97][rank]+(rng()-.5)*.17)
      const w=(.87+.28*rng())*[.0144,.0102,.0079][rank]
      const split=a+.65*(rng()-.5)
      Object.assign(job,{end,w,split,bend:(rng()-.5)*.015})
      if(rank<2){
        job.plus={start:end,angle:split+.51+.41*rng(),rank:rank+1}
        job.minus={start:end,angle:split-.57-.49*rng(),rank:rank+1}
        queue.push(job.plus,job.minus)
      }
    }
    for(const job of queue){
      const {start,end,angle:a,rank,w,split,bend,plus,minus}=job
      if(short&&rank===2)break
      const terminal=rank===(short?1:2)
      if(short&&terminal){
        end.y+=crown*.31
        end.addScaledVector(direction(a),.017)
      }
      const axis=end.clone().sub(start).normalize()
      const side=direction(split+turn/4)
      const curve=side.clone().multiplyScalar(bend)
      curve.addScaledVector(direction(a),rank===2?.0035:-.002)
      const middle=start.clone().lerp(end,.51).add(curve)
      const pigment=t=>mix(levels[rank],levels[terminal?3:rank+1],terminal?t*t:t)
      const point=(p,n,t,u,tint=pigment(t))=>{
        const progress=(rank+t*(short&&terminal?2:1))/3
        const shade=(.61+.51*progress)*(.95+.18*n.y+.12*n.x)
        return b.point(p,n,tint,progress,u,shade,origin,level,-.2)
      }

      // Share the last pair of vertices across a fork in the stand mesh.
      // At medium range a third vertex makes a small saddle at the split.
      if(!level){
        const normal=vec().crossVectors(side,axis).normalize()
        const emit=compact?(i,j,k)=>b.triangle(i,j,k,0):b.coarseTriangle
        const cross=job.cross?side.clone().lerp(job.cross,.38).normalize():side
        if(!terminal)plus.cross=minus.cross=cross
        function rails(c,t,r){
          return [-1,1].map(s=>{
            const p=c.clone().addScaledVector(cross,s*r)
            const n=normal.clone().addScaledVector(cross,s*.91).addScaledVector(up,.77).normalize()
            return point(p,n,t,s)
          })
        }
        let prev=job.rails??rails(start,0,w*1.17)
        const step=row=>{
          emit(...prev,row[0]);emit(row[0],prev[1],row[1])
          prev=row
        }
        if(!rank&&!compact)step(rails(middle,.49,w))
        step(rails(end,1,w*(compact?(terminal?1.09:1.55):terminal?.86:1.11)))
        if(compact){
          if(!terminal)plus.rails=minus.rails=prev
        }else{
          const fork=end.clone().addScaledVector(axis,w*.83)
          const apex=point(fork,axis,1,0,terminal?ivory:levels[rank+1])
          emit(...prev,apex)
          if(!terminal){
            plus.rails=[apex,prev[1]]
            minus.rails=[prev[0],apex]
          }
        }
      }
      if(!compact){
        // Ring records keep their emitted index and outward normal so
        // neighbouring sections can be aligned with minimal twist.
        function ring(center,tangent,r,t){
          const x=vec().crossVectors(side,tangent).normalize()
          const z=vec().crossVectors(tangent,x)
          return Array.from({length:sides},(_,j)=>{
            const theta=turn*j/sides
            const dir=x.clone().multiplyScalar(Math.cos(theta)).addScaledVector(z,Math.sin(theta))
            const flare=.096*Math.sin(3*theta+5*a+4*t)
            const p=center.clone().addScaledVector(dir,r*(1+flare))
            const n=dir.clone().addScaledVector(tangent,terminal&&t===1?.63:flare).normalize()
            const blanched=terminal&&t===1
            const tint=blanched?mix(edge,ivory,.18+1.3*flare):pigment(t)
            return {dir,id:point(p,n,t,Math.sin(theta),tint)}
          })
        }
        function join(a,z){
          let shift=0,score=-Infinity
          for(let j=0;j<sides;j++){
            let s=0
            for(let k=0;k<sides;k++)s+=a[k].dir.dot(z[(k+j)%sides].dir)
            if(s>score){score=s;shift=j}
          }
          for(let k=0;k<sides;k++){
            const l=(k+1)%sides
            const u=a[k].id,v=a[l].id,p=z[(k+shift)%sides].id,q=z[(l+shift)%sides].id
            b.triangle(u,v,p,band)
            b.triangle(p,v,q,band)
          }
        }
        const startDir=middle.clone().sub(start).normalize(),endDir=end.clone().sub(middle).normalize()
        const foot=job.ring??ring(start,startDir,w*1.12,0)
        const top=ring(end,endDir,w*(terminal?.82:1.1),1)
        const mid=level&&terminal?null:ring(middle,axis,w*(terminal?1.09:.94),.49)
        if(mid){join(foot,mid);join(mid,top)}else join(foot,top)
        if(terminal){
          const cap=point(end.clone().addScaledVector(endDir,w*.52),endDir,1,0,ivory)
          for(let j=0;j<sides;j++)b.triangle(top[j].id,top[(j+1)%sides].id,cap,band)
        }else{
          const seam=[]
          for(let j=1;j<half;j++){
            const t=turn*j/sides,x=Math.cos(t)
            const d=top[0].dir.clone().multiplyScalar(x).addScaledVector(endDir,Math.sin(t))
            const p=end.clone().addScaledVector(d,w*.88)
            seam.push({dir:d,id:point(p,d,1,x)})
          }
          plus.ring=[...top.slice(0,half+1),...seam.slice().reverse()]
          minus.ring=[...top.slice(half),top[0],...seam]
        }
      }
    }
  }
}

// Soft lobes with a recessed osculum and an irregular lip. The skirt
// meets the substrate all around the outside of each cushion.
function cushion(b,rng,{vec,turn,paint,leaf},variant,compact,macro){
  const origin=vec(),phase=rng()*turn
  const root=paint(0x390e36,0x431221,.05,leaf)
  const skin=paint(0xae1953,0xcf3035,.13,leaf)
  const flesh=paint(0xe64a86,0xfb6254,.17,leaf)
  const lip=paint(0xff8795,0xff8a52,.18,leaf)
  const angle=phase+variant*1.28
  function lobe(x,z,w,d,height,spin,small){
    const c=Math.cos(spin),s=Math.sin(spin)
    // Raised pores on the shoulders disrupt an otherwise smooth dome.
    // Their centres coincide with ring samples at the near level.
    const vents=small||compact?[]:[[.27,5],[.39,23],[.51,33],[.63,13]].map(([r,k])=>{
      const a=turn*(k+variant*3)/36
      return [r*Math.cos(a),r*Math.sin(a)]
    })
    function pitting(t,a){
      let d=1
      for(const [u,v] of vents){
        const x=t*Math.cos(a)-u,z=t*Math.sin(a)-v
        d=Math.min(d,x*x+z*z)
      }
      return Math.exp(-d/.009)
    }
    function surface(t,a){
      const theta=t*turn*.25
      const u=Math.cos(a),v=Math.sin(a)
      const crease=Math.sin(3*a+phase+.53)+.43*Math.sin(5*a+spin)
      const swell=Math.sin(theta)*(1+(compact?.053:.104)*crease-.05*t**12)
      const dx=swell*u+.19*(1-t),dz=swell*v-.077*(1-t)
      const cap=Math.max(0,Math.cos(theta))**.81
      const scallop=Math.sin(6*a+2*t+spin)*Math.cos(13*t+phase)
      const lobe=1+(.125*crease+.108*Math.cos(2*a-spin)+(compact?0:.112*scallop))*t
      const hole=compact?0:Math.exp(-((t/.062)**2))
      const rim=compact?0:Math.exp(-(((t-.109)/.074)**2))
      const pit=pitting(t,a)
      const pores=macro?.014*t*Math.cos(21*a+spin)*Math.sin(57*t+8*Math.cos(a)):0
      const rise=cap*lobe-.059*t**7+.136*rim-.36*hole+.51*pit*(.79-pit)+pores
      return vec(x+w*dx*c-d*dz*s,height*rise,z+w*dx*s+d*dz*c)
    }
    const level=small?1:0
    function vertex(t,a){
      const p=surface(t,a)
      const along=surface(t,a+.001).sub(surface(t,a-.001))
      const slope=surface(Math.min(1,t+.001),a).sub(surface(Math.max(0,t-.001),a))
      const n=t?vec().crossVectors(along,slope).normalize():vec(0,1,0)
      const h=Math.max(0,Math.min(1,p.y/height))
      const pit=pitting(t,a),pore=!compact&&(t<.082||pit>.96)
      const light=(.48+.52*h)*(.901+.22*n.y+.16*n.x+.124*Math.sin(7*a+spin)*t)
      const body=h<.48?mix(root,skin,h/.48):mix(skin,flesh,(h-.48)/.52)
      const pigment=pore?root:!compact&&t<.15?lip:mix(body,lip,.61*pit)
      return b.point(p,n,pigment,.5+.5*t*Math.sin(a),t*Math.cos(a),pore?.39:light,origin,level,-.2)
    }
    const steps=macro?small?24:90:compact?12:small?9:36
    const bands=macro?Array.from({length:small?13:29},(_,i)=>(i+1)/(small?13:29)):compact?[.555,1]:small?[.116,.58,1]:[.049,.079,.102,.136,.19,.27,.39,.51,.63,.74,.85,.94,1]
    const center=vertex(0,0)
    const rings=bands.map(t=>Array.from({length:steps},(_,i)=>vertex(t,turn*i/steps)))
    function mesh(rows,step,emit){
      let prev
      for(const row of rows){
        for(let i=0;i<steps;i+=step){
          const j=(i+step)%steps
          if(!prev)emit(center,row[j],row[i])
          else{emit(prev[i],prev[j],row[i]);emit(row[i],prev[j],row[j])}
        }
        prev=row
      }
    }
    if(!compact&&!small&&!macro)mesh([rings[2],rings[6],rings[9],rings[12]],3,b.coarseTriangle)
    mesh(rings,1,(i,j,k)=>b.triangle(i,j,k,compact?0:small?1:2))
  }
  const h=.094*(.94+.045*variant)
  lobe(0,0,.134,.109,h,angle,false)
  if(!compact){
    for(const delta of [1.71,2.88,4.04]){
      const a=angle+delta+.29*rng()
      lobe(.114*Math.cos(a),.101*Math.sin(a),.059+.014*rng(),.048+.01*rng(),h*(.35+.32*rng()),a+.79,true)
    }
  }
}

export function reefShape(kind,b,rng,h,variant,compact,macro=false){
  if(kind==='cushionSponge')cushion(b,rng,h,variant,compact,macro)
  else if(kind==='antlerAlga')antler(b,rng,h,variant,compact)
  else if(kind==='reefRose')rose(b,rng,h,variant,compact)
  else coralWeed(b,rng,h,variant,compact)
}
