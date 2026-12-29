import {blade,tuft,floret,planeFrame,berry} from './botany.js'

const pi=Math.PI,turn=pi*2,golden=2.39996323

// Clamp-sampled radial tissue. The same compact map serves every pad,
// including on a custom renderer. Mipmaps soften the side veins at range.
export function padPixels(){
  const n=128,data=new Uint8Array(n*n*4)
  const sat=x=>Math.min(1,Math.max(0,x))
  for(let i=0;i<n*n;i++){
    const u=(i%n+.5)/n,v=(Math.floor(i/n)+.5)/n
    const x=(u-.5)/.485,y=(v-.5)/.47
    const r=Math.hypot(x,y),a=Math.atan2(x,y)
    const vein=12*a+.44*Math.sin(5*a+2.7*r)+.34*Math.sin(3*a-5*r)
    const mid=Math.cos(vein),branch=Math.cos(61*r+2.91*mid+.55*Math.sin(3*vein))
    const ribs=sat((mid-.874)*8)*(.48+.52*sat(r*6))
    const fine=sat((branch-.72)*4)*sat((1-mid)*3)
    const flecks=Math.sin(17*x+2.6*Math.sin(11*y))*Math.cos(22*y-2.1*Math.sin(13*x))
    data[i*4]=Math.round(255*sat((flecks-.56)*1.5)*sat(2*r))
    data[i*4+1]=Math.round(127+27*ribs+9*fine+6*mid+7*flecks)
    data[i*4+2]=Math.round(124+7*Math.cos(x*16+v*.93)+4*Math.cos(x*39))
    data[i*4+3]=Math.round(255*sat((r-.947)*19))
  }
  return {data,width:n,height:n}
}

// Only the visible waterline is modeled. A floating rosette uses Y = 0 as
// its water surface. The host can move that plane without changing the seed.
export function aquaticShape(kind,b,rng,h,variant,compact=false){
  if(kind==='arrowhead')return arrowhead(b,rng,h,variant)
  if(kind==='floweringRush')return floweringRush(b,rng,h,variant)
  if(kind==='marshMarigold')return marshMarigold(b,rng,h,variant)
  if(kind==='frogbit'||kind==='pondweed'||kind==='waterCrowfoot'){
    return smallFloats(kind,b,rng,h,variant,compact)
  }
  return lilies(b,rng,h,variant,kind==='yellowPondLily',compact)
}

// The radial seam is deliberately open. Opposing lobes meet at the petiole,
// leaving a wedge of visible water. Vein ridges share the lamina vertices.
function pad(b,h,c,angle,r,mat,style,compact){
  const {vec,direction,across}=h,d=direction(angle),side=across(d)
  const {aspect=1,notch=.24,cup=.06,lobes=0,tilt=.011,raised=0,level=0}=style
  const n=compact?10:style.steps??30
  const up=vec(0,1,0).addScaledVector(d,-raised).normalize()
  const origin=c.clone().addScaledVector(d,-.136*r*aspect)
  const core=b.point(origin,up,mat,.5,0,.81,c,level,-.2)
  let last
  const rings=compact?[1]:n<16?[.77,1]:[.58,.91,1]
  for(const t of rings){
    let first
    for(let i=0;i<=n;i++){
      const a=-pi+notch+(turn-2*notch)*i/n,co=Math.cos(a),si=Math.sin(a)
      const lobe=lobes?.78+.22*Math.cos(lobes*a):1
      const lip=1+.016*Math.sin(5*a+angle)+.021*Math.cos(a*3-angle)
      const radial=r*t*(1+t*(lobe*lip-1))
      const x=aspect*(radial*co-.136*r*(1-t))
      const z=radial*si*(1+.092*co)
      const ridge=compact?0:i%3===0?.009:.0
      const y=r*(t*t*cup*(.79+.31*Math.cos(a*3+angle))+t*tilt*si+ridge*t)+x*raised
      const p=c.clone().addScaledVector(d,x).addScaledVector(side,z)
      p.y+=y
      const face=up.clone().addScaledVector(d,-2*cup*t*co).addScaledVector(side,-2*cup*t*si-tilt)
      const shade=(.864+.13*t+.046*Math.sin(4*a+angle))*(i%3===0?1.073:1)*(t===1?1.073:1)
      const k=b.point(p,face.normalize(),mat,.5+.47*t*co,.97*si*t,shade,c,level,-.2)
      if(!i)first=k
      else if(last===undefined)b.triangle(core,k,k-1,level)
      else{
        b.triangle(last+i-1,last+i,k,level)
        b.triangle(last+i-1,k,k-1,level)
      }
    }
    last=first
  }
  return origin
}

function lilies(b,rng,h,v,yellow,compact){
  const {vec,direction,paint,step,leaf,flower}=h
  const leaves=(yellow?[0x527834,0x72873a,0x3b692e,0x86813e]:[0x376844,0x618137,0x486f37,0x736d32])
    .map((c,i)=>paint(c,[0x735237,0xb99247,0x646537,0x924531][i],.66,leaf))
  const stem=paint(0x63833c,0x8c672d,.37)
  const phase=.7+v*.54+rng()*.23
  const count=[6,5,7][v]
  const pads=[]
  // Draw all placement traits before adding local detail. The compact
  // version therefore uses exactly the same pad centers and headings.
  for(let i=0;i<count;i++){
    const a=phase+i*turn/count+.36*(rng()-.5)
    const small=i===count-1||i===2
    const r=(yellow?.125:.142)*(.78+.27*rng())*(small?.67:1)
    // The stalks fan away from one rhizome at different lengths. Young
    // pads fill one of the gaps, while older leaves lie on the outside.
    const reach=small?.13+.104*rng():.196+.084*rng()
    const center=step(vec(),direction(a),reach,.0024+.0008*rng())
    const rotation=a+(rng()-.5)*2.21
    // Seat a pad above a neighbour only where their rims meet.
    const extra=yellow?.285:.014
    for(const q of pads){
      const theta=Math.atan2(center.z-q.center.z,center.x-q.center.x)
      const reach=r*(1+extra*Math.cos(rotation-theta)**2)+q.r*(1+extra*Math.cos(q.a-theta)**2)
      if(Math.hypot(center.x-q.center.x,center.z-q.center.z)<reach+.004){
        center.y=Math.max(center.y,q.center.y+.0086)
      }
    }
    pads.push({a:rotation,r,center})
  }
  for(const [i,{a,r,center}] of pads.entries()){
    pad(b,h,center,a,r,leaves[(i+v)%4],{
      aspect:yellow?1.29:1.014,notch:yellow?.20:.108+.04*(i%3),cup:i===2?.138:.037+.011*(i%3),
      tilt:i===2?.054:.014,steps:yellow?27:33
    },compact)
  }
  const up=vec(0,1,0)
  const tint=yellow?[0xf6bd15,0xffdb37,0xf1a608]:[0xf8f2e7,0xfbf7f0,0xeccfce]
  const petals=tint.map(c=>paint(c,yellow?0xa57722:0xd9aa76,.8,flower))
  const pistil=paint(yellow?0xcf8220:0xffae0e,0x996028,.55,flower)
  const bright=paint(0xffda43,0xbe731c,.72,flower)
  const bud=paint(yellow?0x9ca43e:0x558039,0x815b2f,.47,h.grain)
  const seam=paint(yellow?0xc0ad35:0x89a152,0x604e27,.53,h.grain)
  for(let j=0;j<(v===1?2:1);j++){
    const a=phase+j*pi/count,d=direction(a)
    const joint=step(vec(),d,j?.144:.046,.001)
    const c=step(joint,d,j?.014:.011,(yellow?.106:.027)*(1-.18*j))
    const n=up.clone().addScaledVector(d,.115+.116*j).normalize()
    const size=(j?.78:1)*(yellow?.045:.085)
    const {ray}=planeFrame(h,n)
    b.stalk([joint,c],[.0056,.0048],stem,0,compact?3:5)
    // A folded calyx stays on its stalk on both sides of flowering.
    const base=c.clone().addScaledVector(n,-size*.097)
    const radius=size*(yellow?.372:.231)
    if(compact)tuft(b,h,c,radius,radius*1.04,bud,0,a,5,.04,c)
    else{
      berry(b,h,base,radius,1.31,bud,0,-.2,c,9)
      for(let i=0;i<5;i++){
        const d=ray(a+turn*i/5)
        const foot=base.clone().addScaledVector(d,radius*.98)
        const tip=base.clone().addScaledVector(n,radius*1.51).addScaledVector(d,radius*.21)
        b.thread(foot,tip,radius*.43,i*1.38,seam,1,.04,.57,c)
      }
    }
    if(compact){
      tuft(b,h,c,size*(yellow?.94:.85),size*(yellow?.93:.4),petals[0],0,a,8,.27)
      tuft(b,h,c.clone().addScaledVector(n,size*.39),size*.35,size*.32,pistil,0,a,5,.27,c)
      continue
    }
    if(yellow){
      // Five broad sepals form a golden cup above the elongated pads.
      for(let i=0;i<5;i++){
        const angle=a+i*turn/5,face=ray(angle)
        const side=ray(angle+pi*.5)
        let first
        for(let k=0;k<5;k++){
          const t=k*.25,r=[.15,.84,1,.96,.78][k]*size,w=[.28,.6,.81,.76,.35][k]*size
          for(const s of [-1,0,1]){
            const p=c.clone().addScaledVector(face,r*(1-.23*s*s)).addScaledVector(n,size*(t*1.14-.21+.045*s*s))
              .addScaledVector(side,s*w)
            const normal=face.clone().addScaledVector(n,t-.41).addScaledVector(side,s*.47).normalize()
            const id=b.point(p,normal,petals[i%3],t,s,.81+.19*t,c,0,.25)
            if(s===-1)first=id
          }
          if(k)b.strip(first,3,0)
        }
      }
      const core=c.clone().addScaledVector(n,size*.66)
      berry(b,h,core,size*.49,.57,pistil,0,.25,c,9)
      for(let i=0;i<14;i++){
        const p=core.clone().addScaledVector(n,.013)
        b.thread(p,p.clone().addScaledVector(ray(turn*i/14),size*.43),.003,i*.41,bright,1,.25,.46,c)
      }
    }else{
      // The guard petals lie low on the water. Each inner ring rises
      // more steeply, surrounding the pollen with a hollow white crown.
      for(let ring=0;ring<4;ring++){
        const count=[11,9,8,7][ring],lift=[.11,.48,.96,1.67][ring]+j*.34
        const tier=ring===1?1:ring===3?2:0
        for(let i=0;i<count;i++){
          const theta=a+turn*i/count+ring*.441
          const d=ray(theta),side=ray(theta+pi*.5)
          const axis=d.clone().addScaledVector(n,lift+.07*Math.sin(theta*4)).normalize()
          const surface=n.clone().addScaledVector(d,-lift).normalize()
          const length=size*(1.12-.099*ring)*(.97+.046*Math.sin(i+v))
          const mat=petals[ring===0&&i%3===0?2:i%2]
          for(let k=0;k<=4;k++){
            const t=k/4,w=[.027,.158,.205,.152,.008][k]*length
            let first
            for(const sign of [-1,0,1]){
              const p=c.clone().addScaledVector(axis,t*length).addScaledVector(side,sign*w)
                .addScaledVector(surface,length*(.119*t*(1-t)+.041*sign*sign*Math.sin(pi*t)))
              const normal=surface.clone().addScaledVector(side,-.4*sign).addScaledVector(axis,.19*t)
              const id=b.point(p,normal.normalize(),mat,t,sign,.54+.42*t,c,tier,.23)
              if(sign===-1)first=id
            }
            if(k)b.strip(first,3,tier)
          }
        }
      }
      const corona=c.clone().addScaledVector(n,.031)
      tuft(b,h,corona,size*.26,size*.156,pistil,0,a,10,.23,c)
      for(let i=0;i<32;i++){
        const r=ray(golden*i)
        const tip=corona.clone().addScaledVector(r,size*(.19+.108*Math.sin(i*1.71))).addScaledVector(n,.015+.005*Math.cos(i))
        b.thread(c,tip,.0047,a+i*golden,bright,1,.23,.69,c)
        tuft(b,h,tip,.0032,.005,i%2?pistil:bright,2,a+i,4,.23,c)
      }
    }
  }
}

function smallFloats(kind,b,rng,h,v,compact){
  const {vec,paint,direction,step,leaf,flower,grain}=h
  const weed=kind==='pondweed',frog=kind==='frogbit'
  const leaves=(weed?[0x587337,0x899048,0x917143]:frog?[0x68a43a,0x8db348,0x49833c]:[0x4c8836,0x589747,0x386935])
    .map(c=>paint(c,0xa2873d,.65,leaf))
  const stalk=paint(0x63833c,0x887139,.4),seed=paint(0x83562e,0x5d4524,.47,grain)
  const white=paint(0xfffaf3,0xd3c390,.82,flower),butter=paint(0xfac128,0xa6732e,.63,flower)
  const phase=v*.6+.32*rng()
  const n=weed?8:frog?7:10
  for(let i=0;i<n;i++){
    const angle=phase+i*golden
    const radius=(weed?.031:frog?.034:.039)*(.76+.31*rng())
    const dist=(weed?.067:.037)+(i/n)*(weed?.041:.054)
    const p=step(vec(),direction(angle),dist,.002+.0013*(i%3))
    pad(b,h,p,angle,radius,leaves[i%3],{aspect:weed?2.16:frog?.91:1,
      cup:frog?.108:.036,lobes:!frog&&!weed?5:0,notch:weed?0:frog?.33:.38,
      steps:weed?11:frog?14:20,level:i<5?0:i<8?1:2},compact)
  }
  for(let j=0;j<(weed?1:frog?2:4);j++){
    const a=phase+j*golden,d=direction(a)
    const base=step(vec(),d,j?.051:.008,.001)
    const top=step(base,d,.019,(weed?.091:.051)+.009*Math.cos(a))
    const tier=j===0||!frog&&j===1?0:1,stamp=b.mark()
    b.stalk([base,top],[.0018,.0012],stalk,tier,3)
    if(weed){
      const p=top.clone().lerp(base,.52)
      b.stalk([p,top],[.0053,.0036],seed,0,compact?3:5,.11,p)
      if(!compact)for(let i=0;i<16;i++){
        const point=p.clone().lerp(top,i/16).addScaledVector(direction(a+i*golden),.0042)
        tuft(b,h,point,.0037,.0049,i%2?seed:leaves[1],1,a+i,4,.13)
      }
    }else{
      tuft(b,h,top,.0036,.0039,stalk,tier,a,4,-.2,top)
      const normal=d.clone().multiplyScalar(.49);normal.y=1
      const {ray,n}=planeFrame(h,normal)
      const r=frog?.019:.015,petals=frog?3:5
      for(let i=0;i<petals;i++){
        const q=ray(a+turn*i/petals)
        b.petal(top,q,n,r,white,tier,.24,top,compact)
        if(frog&&!compact)b.petal(top,ray(a+turn*i/petals+.37),n,r*.94,white,1,.24,top)
      }
      tuft(b,h,top.clone().addScaledVector(n,.003),r*.31,r*.29,butter,tier,a,5,.24,top)
    }
    b.attach(stamp,tier,base)
  }
}

// A long terminal blade and two tapering basal lobes share one petiole.
function arrowhead(b,rng,h,v){
  const {vec,paint,direction,across,step,leaf,flower}=h
  const stem=paint(0x689241,0x9b8654,.41),white=paint(0xfff8ee,0xc6a571,.84,flower)
  const plum=paint(0x6d3454,0x936537,.54,flower),pollen=paint(0xb38736,0x8d7741,.55,flower)
  const greens=[0x398044,0x699e43,0x4b8933].map(c=>paint(c,0x9d8e41,.77,leaf))
  const root=vec(),up=vec(0,1,0),phase=v*.75+.42
  for(let i=0;i<10;i++){
    const a=phase+i*golden,d=direction(a),side=across(d)
    const level=i<4?0:i<8?1:2,stamp=b.mark()
    const spread=.058+.14*rng(),height=.216+.205*rng()
    const p=step(root,d,spread,height)
    b.stalk([root,step(root,d,spread*.41,height*.59),p],[.005,.004,.0028],stem,level,3)
    const rise=up.clone().addScaledVector(d,.37+.86*rng()).normalize()
    const normal=side.clone().cross(rise).normalize()
    const scale=.79+.35*rng(),mat=greens[i%3]
    // Both halves share the same curved spine. The petiole is the origin
    // of the wind and wetness weight, including for the two backward lobes.
    function sample(x,y){
      const curl=Math.max(0,(y-.14)/.103)
      const lift=.011*Math.sin(13*y)-.024*curl*curl-.32*Math.abs(x)
      const slope=.143*Math.cos(13*y)-.048/.103*curl
      const q=p.clone().addScaledVector(rise,scale*y).addScaledVector(side,scale*x)
        .addScaledVector(normal,scale*lift)
      const face=normal.clone().addScaledVector(side,.36*Math.sign(x)).addScaledVector(rise,-slope).normalize()
      const t=Math.hypot(x,y)/.243
      return b.point(q,face,mat,t,x/.077,.94+.43*y-1.6*Math.abs(x),p,level,-.2)
    }
    const base=sample(0,0),rib=sample(0,.048),neck=sample(0,.148)
    const bend=level===2?sample(0,.208):null,apex=sample(0,.243)
    for(const s of [-1,1]){
      const lobe=sample(s*.061,-.14),heel=sample(s*.074,-.039)
      const shoulder=sample(s*.069,.056),edge=sample(s*.031,.148)
      b.triangle(base,lobe,heel,level)
      b.triangle(base,heel,rib,level)
      if(level){
        const wing=sample(s*.077,.013)
        b.triangle(rib,heel,wing,level)
        b.triangle(rib,wing,shoulder,level)
      }else b.triangle(rib,heel,shoulder,level)
      b.triangle(rib,shoulder,neck,level)
      b.triangle(neck,shoulder,edge,level)
      if(level===2){
        const tip=sample(s*.010,.208)
        b.triangle(neck,edge,bend,level)
        b.triangle(bend,edge,tip,level)
        b.triangle(bend,tip,apex,level)
      }else b.triangle(neck,edge,apex,level)
    }
    b.attach(stamp,level,root)
  }
  const tip=step(root,direction(phase),.049,.671)
  b.stalk([root,tip],[.006,.0028],stem,0,4)
  for(let j=0;j<4;j++)for(let i=0;i<3;i++){
    const a=phase+i*turn/3+j*.62,d=direction(a),tier=j%2===0?0:1,start=b.mark()
    const p=root.clone().lerp(tip,.63+j*.117),end=step(p,d,.053-.007*j,.03)
    b.stalk([p,end],[.0017,.0013],stem,tier,3)
    const {n,ray}=planeFrame(h,d.clone().addScaledVector(up,.72))
    for(let k=0;k<3;k++){
      const a=k*turn/3+.26
      for(const bias of [-.222,.222])b.petal(end,ray(a+bias),n,.023,white,tier,.21,end,true)
      b.petal(end.clone().addScaledVector(n,.001),ray(a),n,.009,plum,tier,.21,end,true)
    }
    tuft(b,h,end.clone().addScaledVector(n,.0034),.0046,.005,pollen,tier,a,6,.21,end)
    b.attach(start,tier,p)
  }
}

function floweringRush(b,rng,h,v){
  const {vec,direction,step,paint,leaf,flower}=h
  const stem=paint(0x647538,0x95773d,.47),twigs=paint(0x8e665c,0x956746,.4)
  const green=[0x44713b,0x738a40,0x577d3d].map(c=>paint(c,0xa18a4a,.76,leaf))
  const pink=paint(0xed98b3,0xaf8468,.81,flower),light=paint(0xffd0d6,0xc18674,.84,flower)
  const center=paint(0x953653,0x925c45,.55,flower)
  const root=vec(),phase=.47*v+.26,up=vec(0,1,0)
  for(let i=0;i<18;i++){
    const a=i*golden+phase
    blade(b,h,root,a,.131+.16*rng(),.253+.47*rng(),.021+.019*rng(),green[i%3],
      i<7?0:i<13?1:2,.115+.076*rng(),a,0,6)
  }
  for(let i=0;i<(v===1?1:2);i++){
    const a=phase+i*2.7,d=direction(a),tier=i?1:0,stamp=b.mark()
    const fork=step(root,d,i?.18:.057,i?.782:.975)
    b.stalk([root,step(root,d,.018,fork.y*.515),fork],[.0067,.0053,.0037],stem,tier,4)
    for(let j=0;j<21;j++){
      const start=b.mark(),t=(j+.37)/21,angle=a+j*golden,ray=direction(angle)
      const reach=(.128+.056*rng())*Math.sqrt(1-t*t)
      const point=step(fork,ray,reach,.014+.15*t)
      const level=Math.max(tier,j%3===0?0:j%3===1?1:2)
      b.thread(fork,point,.0029,angle+pi*.5,twigs,level,.16,.53,fork)
      const n=ray.clone().multiplyScalar(1-t);n.y=.34+t
      floret(b,h,point,n,.019+.009*rng(),j%2?pink:light,level,angle,center)
      if(j%4===0)tuft(b,h,point,.009,.009,pink,level,angle)
      b.attach(start,level,fork)
    }
    b.attach(stamp,tier,root)
  }
}

function marshMarigold(b,rng,h,v){
  const {vec,paint,direction,step,leaf,flower}=h
  const root=vec(),up=vec(0,1,0),phase=.31*v+.9
  const stem=paint(0x50712e,0x927342,.48)
  const greens=[0x3e713e,0x478433,0x638d37].map(c=>paint(c,0x9b903b,.73,leaf))
  const gold=paint(0xffbf0d,0xc37621,.79,flower),light=paint(0xffda28,0xd78b27,.86,flower)
  const honey=paint(0xd38c19,0xa65a26,.55,flower)
  for(let i=0;i<17;i++){
    const a=phase+i*golden,d=direction(a)
    const p=step(root,d,.068+.112*rng(),.066+.133*rng())
    const level=i<6?0:i<13?1:2,stamp=b.mark()
    b.stalk([root,step(root,d,.042,p.y*.67),p],[.0047,.0038,.0027],stem,level,3)
    const n=d.clone().multiplyScalar(.48+.65*rng());n.y=1
    const radius=.058+.04*rng(),mat=greens[i%3]
    // Deep green, rounded leaves with a shallow scalloped edge.
    const {n:face,ray}=planeFrame(h,n)
    const base=b.point(p,face,mat,.34,0,.91,p,level,-.2)
    for(let j=0;j<=21;j++){
      const angle=-2.79+5.58*j/21
      const dir=ray(a+angle)
      const r=radius*(.86+.26*Math.cos(angle)+.071*Math.sin(angle*9))
      const q=p.clone().addScaledVector(dir,r).addScaledVector(face,
        radius*(.029+.115*Math.sin(3*angle)-.14*Math.cos(angle)))
      const normal=face.clone().addScaledVector(dir,.23).normalize()
      const k=b.point(q,normal,mat,.5+.48*Math.cos(angle),Math.sin(angle),j%3===0?1.09:.88,p,level,-.2)
      if(j)b.triangle(base,k-1,k,level)
    }
    b.attach(stamp,level,root)
  }
  for(let i=0;i<8;i++){
    const a=phase+i*golden,d=direction(a)
    const rootLeaf=step(root,d,.059,.128),tier=i<4?0:i<6?1:2,start=b.mark()
    const c=step(root,d,.09+.093*rng(),.245+.124*rng())
    b.stalk([root,rootLeaf,c],[.0053,.0033,.0021],stem,tier,3)
    const {n,ray}=planeFrame(h,d.clone().multiplyScalar(.61+.38*rng()).add(up))
    const r=.027+.011*rng()
    for(let j=0;j<6;j++){
      const petal=ray(a+turn*j/6).addScaledVector(n,.13+.08*Math.sin(j)).normalize()
      b.petal(c,petal,n,r,j%2?light:gold,tier,.23,c)
    }
    const p=c.clone().addScaledVector(n,.006)
    tuft(b,h,p,r*.29,r*.25,honey,tier,a,8,.23,c)
    for(let j=0;j<10;j++){
      const q=p.clone().addScaledVector(ray(j*golden),r*.25).addScaledVector(n,.004)
      tuft(b,h,q,.0031,.0032,light,Math.max(1,tier),j,4,.23,c)
    }
    b.attach(start,tier,root)
  }
}
