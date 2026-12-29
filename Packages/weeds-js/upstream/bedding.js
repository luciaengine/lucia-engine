import {blade,tuft,floret,planeFrame,berry} from './botany.js'

const pi=Math.PI,turn=pi*2,golden=2.39996323

// Low plants for flower beds, troughs and pots. Local metres, one crown each.
export function beddingShape(kind,b,rng,h,variant=0){
  if(kind==='blueFescue')return fescue(b,rng,h,variant)
  if(kind==='variegatedSedge')return variegated(b,rng,h,variant)
  if(kind==='threadleafCoreopsis')return coreopsis(b,rng,h,variant)
  if(kind==='petunia')return petunia(b,rng,h,variant)
  return chrysanthemum(b,rng,h,variant)
}

// A narrow arching leaf. The margin may carry a second pigment.
function strap(b,h,base,a,reach,rise,arch,width,mat,margin,level,steps,twist){
  const {direction,step,across,vec}=h,d=direction(a),side=across(d)
  for(let j=0;j<=steps;j++){
    const t=j/steps,slope=(rise+arch*pi*Math.cos(pi*t))/reach
    const c=step(base,d,reach*t,rise*t+arch*Math.sin(pi*t),reach*.09*twist*t*t)
    const w=width*.5*Math.min(1,.55+2.1*t)*(1-t**3)+width*.012
    const n=vec(-d.x*slope,1,-d.z*slope).normalize(),roll=twist*t*.8
    const s=side.clone().multiplyScalar(Math.cos(roll)).addScaledVector(n,Math.sin(roll))
    const row=margin?[-1,0,1]:[-1,1]
    let k
    for(const e of row){
      const p=c.clone().addScaledVector(s,e*w)
      if(margin&&e)p.addScaledVector(n,w*.3)
      const face=n.clone().addScaledVector(s,-e*.35).normalize()
      const id=b.point(p,face,e&&margin?margin:mat,t,e,.62+.42*t,base,level,-.2)
      k??=id
    }
    if(j)b.strip(k,row.length,level)
  }
}

function fescue(b,rng,h,v){
  const {vec,paint,step,direction,leaf,grain}=h,root=vec()
  const blues=[[0x7f9fa6,0x95b2b4,0x68898f],[0x8aa79f,0xa1bab0,0x70917f],[0x7793a8,0x94aebe,0x5f7f93]][v].map(c=>paint(c,0xb3a77c,.8,leaf))
  const culm=paint(0xa9ab78,0xc2ab74,.4),ear=paint(0xb9ac7c,0xc9b483,.6,grain)
  // The tussock is a dense dome: upright in the heart, combed outwards at its rim.
  for(let i=0;i<150;i++){
    const tier=i<44?0:i<90?1:2,u=(i*.754878+.13)%1,out=Math.sqrt(u)
    const a=i*golden+(rng()-.5)*.6,base=step(root,direction(a),.034*out,0)
    const reach=.035+.115*out+.03*rng(),rise=.215-.15*out*out+.035*rng()
    strap(b,h,base,a,reach,rise,.02+.045*out,tier===0?.0062:.0044,blues[i%3],null,tier,tier===0?4:5,(rng()-.5)*1.4)
  }
  for(let i=0;i<7;i++){
    const tier=i<3?0:i<5?1:2,a=.6+i*golden,d=direction(a),stamp=b.mark()
    const top=step(root,d,.05+.05*rng(),.3+.06*rng()),neck=step(root,d,.03,.17)
    b.stalk([root,neck,top],[.0014,.0012,.0008],culm,tier,3)
    for(let j=0;j<4;j++)tuft(b,h,neck.clone().lerp(top,.66+.11*j),.0055-.0008*j,.014,ear,Math.max(tier,j%2),a+j,4,.1,root)
    b.attach(stamp,tier,root)
  }
}

function variegated(b,rng,h,v){
  const {vec,paint,step,direction,leaf}=h,root=vec()
  const greens=[[0x4d7a3c,0x5f8c46],[0x3f7041,0x557f4d],[0x5e8541,0x739a4d]][v].map(c=>paint(c,0x9c9152,.82,leaf))
  const cream=paint([0xe9e7b4,0xf0efd6,0xe6dc8b][v],0xd8c78c,.9,leaf)
  for(let i=0;i<92;i++){
    const tier=i<34?0:i<62?1:2,out=Math.sqrt((i*.754878+.4)%1)
    const a=i*golden+(rng()-.5)*.5,base=step(root,direction(a),.04*out,0)
    strap(b,h,base,a,.07+.2*out+.05*rng(),.3-.24*out*out+.06*rng(),.05+.1*out,tier===0?.0145:.0115,
      greens[i%2],cream,tier,tier===0?5:6,(rng()-.5)*1.2)
  }
}

// Flat daisy with one ring of broad rays. The blunt outer edge gives the wheel its outline.
function wheel(b,h,p,normal,r,count,colors,eye,tier,phase,joint){
  const {n,ray}=planeFrame(h,normal)
  for(let i=0;i<count;i++){
    const a=phase+i*turn/count,d=ray(a),e=ray(a+pi/2),mat=colors[i%colors.length],w=r*pi/count*.86
    const k=b.point(p,n,mat,0,0,.74,joint,tier,.2)
    for(const s of [-1,1])b.point(p.clone().addScaledVector(d,r*.62).addScaledVector(e,s*w*.86).addScaledVector(n,r*.13),
      n.clone().addScaledVector(e,s*.25).normalize(),mat,.6,s,.95,joint,tier,.2)
    for(const s of [-1,1])b.point(p.clone().addScaledVector(d,r*(.97+.04*s)).addScaledVector(e,s*w*.5).addScaledVector(n,r*.09),
      n.clone().addScaledVector(d,-.2).normalize(),mat,1,s*.5,1.06,joint,tier,.2)
    b.triangle(k,k+1,k+2,tier);b.triangle(k+1,k+3,k+2,tier);b.triangle(k+2,k+3,k+4,tier)
  }
  const c=p.clone().addScaledVector(n,r*.12)
  const core=b.point(c.clone().addScaledVector(n,r*.13),n,eye,.8,0,1.05,joint,tier,.2)
  for(let i=0;i<5;i++)b.point(c.clone().addScaledVector(ray(i*turn/5+phase),r*.25),n,eye,.4,0,.85,joint,tier,.2)
  b.fan(core,5,tier)
}

function coreopsis(b,rng,h,v){
  const {vec,paint,step,direction,leaf,flower}=h,root=vec()
  const stem=paint(0x6f8a3f,0x8a713c,.4),greens=[0x5e8439,0x76994a,0x4d7534].map(c=>paint(c,0x99874b,.7,leaf))
  const golds=[[0xf6c81c,0xffdb3f],[0xf3e27c,0xfaeea0],[0xeeb012,0xf9c62c]][v].map(c=>paint(c,0xa3762f,.85,flower))
  const eye=paint(0xb47a14,0x6f4a1c,.4,flower)
  for(let i=0;i<34;i++){
    const tier=i<17?0:i<26?1:2,out=Math.sqrt((i+.5)/34),a=i*golden+(rng()-.5)*.4,d=direction(a),stamp=b.mark()
    const top=step(root,d,.225*out,.4-.15*out*out+.05*rng()),bend=step(root,d,.12*out,.19)
    b.stalk([root,bend,top],[.0019,.0016,.001],stem,tier,3)
    // Leaves are split into threads and stand in whorls round the stem.
    for(let j=0;j<5;j++){
      const p=j<2?root.clone().lerp(bend,.45+.5*j):bend.clone().lerp(top,(j-1)*.24)
      for(let k=0;k<5;k++){
        const t=Math.max(tier,k<2?0:k<4?1:2),q=a+j*1.1+k*turn/5
        strap(b,h,p,q,.05+.022*rng(),.022+.028*rng(),.008,t===0?.0072:.004,greens[(i+j+k)%3],null,t,2,.4)
      }
    }
    const n=d.clone().multiplyScalar(.55*out);n.y=1;n.x+=(rng()-.5)*.4;n.z+=(rng()-.5)*.4
    wheel(b,h,top,n,.021+.004*rng(),8,golds,eye,tier,a,top)
    b.attach(stamp,tier,root)
  }
}

function petunia(b,rng,h,v){
  const {vec,paint,step,direction,leaf,flower}=h,root=vec()
  const stem=paint(0x6d8a45,0x8c7743,.4),greens=[0x557f3c,0x6a934a,0x466f36].map(c=>paint(c,0x9a8a4c,.72,leaf))
  const lobe=[[0x6d2c9c,0x8143b2],[0xc22a68,0xd9498a],[0xf0ecf2,0xffffff]][v].map(c=>paint(c,0x8a6170,.86,flower))
  const throat=paint([0x351052,0x6a1038,0xd6d79a][v],0x6b4a55,.6,flower)
  for(let i=0;i<20;i++){
    const tier=i<10?0:i<15?1:2,out=Math.sqrt((i+.5)/20),a=i*golden+(rng()-.5)*.3,d=direction(a),stamp=b.mark()
    const top=step(root,d,.17*out,.2-.12*out*out+.03*rng()),bend=step(root,d,.1*out,.11)
    b.stalk([root,bend,top],[.0032,.0026,.0018],stem,tier,3)
    for(let j=0;j<7;j++){
      const t=Math.max(tier,j<4?0:j<6?1:2),p=j<3?root.clone().lerp(bend,.3+.3*j):bend.clone().lerp(top,(j-2)*.2)
      blade(b,h,p,a+j*golden,.05+.018*rng(),.012+.02*rng(),.031,greens[(i+j)%3],t,.012,a+j,0,t===0?3:4)
    }
    if(i%4!==3){ // trumpet: five fused lobes round a dark throat
      const n=d.clone().multiplyScalar(.35+.75*out);n.y=.9
      const f=planeFrame(h,n),r=.034+.006*rng(),c=top.clone().addScaledVector(f.n,.034),ring=[]
      b.stalk([top,top.clone().lerp(c,.6),c],[.0025,.004,.0075],throat,Math.max(tier,1),4,.2,top)
      const k=b.point(c.clone().addScaledVector(f.n,-r*.32),f.n,throat,0,0,.7,top,tier,.2)
      for(let j=0;j<15;j++){
        const notch=j%3===0,q=f.ray((j+(j%3===1?-.2:j%3===2?.2:0))*turn/15+a),len=r*(notch?.86:1.05)
        ring.push(b.point(c.clone().addScaledVector(q,r*.36).addScaledVector(f.n,-r*.02),f.n.clone().addScaledVector(q,-.5).normalize(),lobe[0],.35,0,.78,top,tier,.2))
        b.point(c.clone().addScaledVector(q,len).addScaledVector(f.n,r*(notch?.02:.13)),f.n.clone().addScaledVector(q,-.18).normalize(),lobe[1],1,0,1.04,top,tier,.2)
      }
      for(let j=0;j<15;j++){const p=ring[j],q=ring[(j+1)%15];b.triangle(k,p,q,tier);b.triangle(p,p+1,q,tier);b.triangle(q,p+1,q+1,tier)}
    }else berry(b,h,top,.006,2.1,lobe[0],tier,.15,top)
    b.attach(stamp,tier,root)
  }
}

function chrysanthemum(b,rng,h,v){
  const {vec,paint,step,direction,leaf,flower}=h,root=vec()
  const stem=paint(0x5d7a40,0x7d683d,.35),greens=[0x3f6636,0x537b42,0x375c33].map(c=>paint(c,0x8d8047,.72,leaf))
  const petals=[[0xf0a215,0xf9bd2c,0xe98a10],[0xc8481c,0xde6a2a,0xa93613],[0xe9c4d6,0xf6dfe9,0xd59ab8]][v].map(c=>paint(c,0x8d6238,.84,flower))
  const heart=paint([0xc87b0e,0x93340f,0xd8c04c][v],0x7a5427,.5,flower)
  // A pinched pot plant is a shallow dome with its flowers shoulder to shoulder.
  for(let i=0;i<30;i++){
    const tier=i<18?0:i<24?1:2,out=Math.sqrt((i+.5)/30),a=i*golden+(rng()-.5)*.2,d=direction(a),stamp=b.mark()
    const top=step(root,d,.165*out,.255-.115*out*out+.014*rng()),bend=step(root,d,.1*out,.12)
    b.stalk([root,bend,top],[.0034,.0027,.0018],stem,tier,3)
    for(let j=0;j<4;j++){
      const t=Math.max(tier,j<2?0:j-1)
      blade(b,h,bend.clone().lerp(top,j*.24),a+j*golden,.055,.004+.02*rng(),.034,greens[(i+j)%3],t,.012,a+j,.12,t===0?3:5)
    }
    const n=d.clone().multiplyScalar(.95*out);n.y=.85
    const f=planeFrame(h,n),r=.026+.005*rng()
    for(let q=0;q<3;q++)floret(b,h,top.clone().addScaledVector(f.n,.003*q),f.n,r*(1-.24*q),petals[q],Math.max(tier,q),a+q*.35,q===0?heart:null,11-q*2,.2)
    b.attach(stamp,tier,root)
  }
}
