import {leafBlade,crownTier} from './kitchen-leaf.js'
import {tuft} from './botany.js'

// Coarse herbs of trodden, manured ground: along walls, beside gates and
// around heaps. Broad root leaves carry the outline, a branched stem the
// brown seed or the burs.
const {sin,sqrt,PI}=Math,turn=2*PI,golden=PI*(3-sqrt(5))

// Half widths from the leaf base to its tip. The first steps rise at once
// for the heart-shaped base of both plants.
const blunt=[.24,.78,.88,.95,1,1,.97,.89,.72,.44,.03],heart=[.34,.8,.95,1,1,.95,.86,.73,.55,.32,.02]

// What a compact plant leaves out still takes its random numbers, so that the rest grows the same.
const skip=(rng,count)=>{for(let i=0;i<count;i++)rng()}

function rootLeaf(b,h,p,angle,f,mats,tier,compact,rng){
  const d=h.direction(angle),base=h.step(p,d,f.stalk,f.lift),mark=b.mark()
  b.stalk([p,h.step(p,d,f.stalk*.45,f.lift*.62),base],[f.girth,f.girth*.8,f.girth*.6],mats.stalk,tier,compact?3:4,-.2,p)
  leafBlade(b,h,base,angle,mats.leaf,{reach:f.length,rise:f.rise,arch:f.arch,width:f.width,bow:f.length*.13*sin(angle*3.7),
    roll:(rng()-.5)*.62,cup:f.cup,ripple:f.ripple,outline:f.outline,vein:.13,pucker:f.pucker,rib:mats.rib,
    level:tier,steps:f.steps,cols:mats.rib&&!tier?7:5,birth:f.birth,compact,joint:p})
  b.attach(mark,tier,p)
}

function dock(b,h,rng,phase,variant,compact){
  const stem=h.paint(0x7c8a45,0x8a4a2c,.5),rib=h.paint(0xa7b56b,0xa86a44,.6,1)
  const leaves=[0x3f6b2c,0x548038,0x6a9440].map((c,i)=>h.paint(c,[0x8f5a2e,0xa2702f,0xa98238][i],.72,1))
  const seed=h.paint(0x7b5a38,0x5c3020,.4,2),count=13,root=h.vec()
  for(let i=0;i<count;i++){
    const u=i/(count-1),tier=compact?0:crownTier(i,count)
    const length=(.31-.1*u)*(.86+.28*rng()),lift=.05+.13*u+.05*rng()
    const f={stalk:.115*(1-.45*u),lift,length,rise:length*(-.12+.86*u),arch:length*(.23-.1*u),
      width:length*(.2+.04*rng()),girth:.0036,cup:.16,ripple:.24,pucker:.035,outline:blunt,steps:10,birth:-.16+.3*u}
    const mats={stalk:stem,leaf:leaves[u>.7?2:i%2],rib},turnBy=phase+i*golden+(rng()-.5)*.3
    if(compact&&crownTier(i,count)===2){rng();continue}
    rootLeaf(b,h,root,turnBy,f,mats,tier,compact,rng)
  }
  for(let s=0;s<1+variant%2;s++){
    const a=phase+1.1+s*2.6,d=h.direction(a),height=(s?.74:.93)*(.95+.1*rng())
    const at=t=>h.step(root,d,(.05+.07*s)*t+.05*t*t,height*t,.02*sin(PI*t))
    const path=[0,.3,.6,.82,1].map(at)
    b.stalk(path,[.0062,.0052,.004,.0026,.0011],stem,s?1:0,compact?3:5,-.2)
    const level=s?1:0
    if(compact&&s){skip(rng,15*5+4*9*5);continue}
    for(let i=0;i<3;i++){                                    // narrow leaves on the stem
      const p=at(.2+.15*i),length=.17-.035*i
      leafBlade(b,h,p,a+1.2+i*golden,leaves[1+i%2],{reach:length,rise:length*.35,arch:length*.24,width:length*.17,
        cup:.2,ripple:.2,outline:blunt,level:Math.max(level,i%2),steps:6,birth:.1,compact,roll:.3*sin(i+a)})
    }
    // Close whorls of winged seed. The gaps between them widen downwards.
    const plume=(from,to,rings,size,tier,axis)=>{
      for(let j=0;j<rings;j++){
        const t=from+(to-from)*(1-(1-j/(rings-1))**1.25),p=axis(t),r=size*(1.12-.62*j/(rings-1))
        tuft(b,h,p,r,r*.92,seed,tier,a+j*1.7,compact?4:5,.3)
        if(compact)continue
        for(let k=0;k<5;k++){
          const w=a+j*1.1+k*turn/5,q=h.step(p,h.direction(w),r*1.25,-r*(.35+.4*rng()))
          b.thread(p,q,r*.62,w+PI/2,seed,2,.32,.4,p)
        }
      }
    }
    plume(.56,1,compact?7:15,.021,level,at)
    if(compact)skip(rng,15*5)
    for(let i=0;i<4;i++){
      const p=at(.5+.085*i),w=a+.7+i*golden,length=.23-.036*i,e=h.step(p,h.direction(w),length*.42,length)
      const tier=Math.max(level,i%2)
      if(compact&&tier){skip(rng,9*5);continue}
      const mark=b.mark()
      b.stalk([p,p.clone().lerp(e,.5).addScaledVector(h.direction(w),length*.07),e],[.0026,.0018,.0008],stem,tier,3,-.1,p)
      plume(.22,1,compact?4:9,.0155,tier,t=>p.clone().lerp(e,t).addScaledVector(h.direction(w),length*.07*sin(PI*t)))
      if(compact)skip(rng,9*5)
      b.attach(mark,tier,p)
    }
  }
}

// One round bur: a dense core, hooked bracts standing off it all around and
// a purple brush on top while it flowers.
function bur(b,h,p,r,mats,tier,phase,compact,birth){
  const c=p.clone().add(h.vec(0,r*.8,0))
  tuft(b,h,c,r*.86,r*.95,mats.bur,tier,phase,compact?5:7,birth,p)
  tuft(b,h,c.clone().add(h.vec(0,r*1.08,0)),r*.6,r*.5,mats.brush,tier,phase+1,compact?4:6,birth,p)
  if(compact)return
  for(let i=0;i<22;i++){
    const u=(i+.5)/22,y=.9-1.7*u,q=sqrt(1-y*y*.9),d=h.direction(phase+i*golden)
    const e=c.clone().addScaledVector(d,q*r*1.42).add(h.vec(0,y*r*1.35,0))
    b.thread(c.clone().addScaledVector(d,q*r*.6).add(h.vec(0,y*r*.6,0)),e,r*.13,phase+i*golden+PI/2,mats.hook,2,birth,.4,p)
  }
}

function burdock(b,h,rng,phase,variant,compact){
  const stem=h.paint(0x7f8a52,0x7c5636,.5),rib=h.paint(0xb4bd80,0xa98a55,.6,1)
  const leaves=[0x4d7436,0x5f8842,0x76994e].map((c,i)=>h.paint(c,[0x8c7538,0x9d8640,0xab9548][i],.66,1))
  const mats={bur:h.paint(0x7c9150,0x7a5535,.45,2),hook:h.paint(0xa3b26e,0x99724a,.6,2),brush:h.paint(0xa8488f,0x8a6a55,.7,3)}
  const root=h.vec(),count=10
  for(let i=0;i<count;i++){
    const u=i/(count-1),tier=compact?0:crownTier(i,count)
    const length=(.5-.17*u)*(.88+.24*rng()),lift=.13+.23*u+.06*rng()
    const f={stalk:.24*(1-.5*u),lift,length,rise:length*(-.32+.8*u),arch:length*(.21-.05*u),width:length*(.35+.05*rng()),
      girth:.0082,cup:.13,ripple:.16,pucker:.045,outline:heart,steps:12,birth:-.16+.26*u}
    const kit={stalk:stem,leaf:leaves[u>.7?2:i%2],rib},turnBy=phase+i*golden+(rng()-.5)*.34
    if(compact&&crownTier(i,count)===2){rng();continue}
    rootLeaf(b,h,root,turnBy,f,kit,tier,compact,rng)
  }
  const d=h.direction(phase+.6),height=1.38*(.94+.12*rng())
  const at=t=>h.step(root,d,.09*t*t,height*t,.035*sin(PI*t*1.2))
  b.stalk([0,.25,.5,.75,1].map(at),[.0125,.0105,.0082,.0056,.003],stem,0,compact?4:6,-.2)
  bur(b,h,at(1),.021,mats,0,phase,compact,.3)
  const boughs=6+variant%2
  for(let i=0;i<boughs;i++){
    const u=i/(boughs-1),p=at(.33+.55*u),a=phase+.4+i*golden,w=h.direction(a),length=(.47-.27*u)*(.9+.2*rng())
    const e=h.step(p,w,length*.72,length*.74),mid=p.clone().lerp(e,.5).add(h.vec(0,-length*.05,0))
    const tier=compact||i%3!==2?0:1
    if(compact&&i%3===2){skip(rng,3*2);continue}
    const mark=b.mark()
    b.stalk([p,mid,e],[.0052,.0038,.0022],stem,tier,compact?3:4,-.15,p)
    const l=.36-.17*u                                          // a leaf in every fork
    leafBlade(b,h,h.step(p,w,.035,-.004),a+.35*(i%2?1:-1),leaves[1+i%2],{reach:l,rise:-l*.1,arch:l*.24,width:l*.31,cup:.14,
      ripple:.15,outline:heart,level:tier,steps:8,birth:.05,compact,joint:p,roll:.4*sin(a)})
    const along=t=>t<.5?p.clone().lerp(mid,t*2):mid.clone().lerp(e,t*2-1)
    for(let j=0;j<4;j++){
      const t=1-.21*j,q=along(t),s=a+(j%2?1:-1)*1.05,size=.0205-.0013*j
      const tierAt=Math.max(tier,j===1?1:j===3?2:0)
      if(compact&&tierAt){if(j)skip(rng,2);continue}
      const tip=j?h.step(q,h.direction(s),.036+.02*rng(),.05+.02*rng()):q
      if(j)b.stalk([q,tip],[.0021,.0016],stem,tierAt,3,.1,q)
      bur(b,h,tip,size,mats,tierAt,s,compact,.28)
    }
    b.attach(mark,tier,p)
  }
}

export function ruderalShape(kind,b,rng,h,variant=0,compact=false){
  const phase=variant*1.31+rng()*2.1
  if(kind==='dock')return dock(b,h,rng,phase,variant,compact)
  if(kind==='burdock')return burdock(b,h,rng,phase,variant,compact)
  throw new RangeError(`Unknown ruderal plant: ${kind}`)
}
