import {plantTaxa} from './taxonomy.js'
import {tuft} from './botany.js'
import {leafBlade} from './kitchen-leaf.js'

const {sin,cos,PI}=Math,golden=PI*(3-Math.sqrt(5))

export const hopProfile=Object.freeze({
  ...plantTaxa.hops,
  label:'Hops',height:4.7,rowSpacing:2.86,spacing:1.04,rootGap:.42,flex:.062,
  detail:4.36,mid:9.33,earth:0x493620,green:0x467c32,gold:0x958447,
  spread:.185,floor:.935,thin:.025,retention:.985,leafLoad:.219,
  pole:.044,blooms:true,branched:true,annual:true
})

export const stubbleProfile=Object.freeze({
  ...plantTaxa.stubble,
  label:'Cereal stubble',height:.17,rowSpacing:.176,spacing:.136,rootGap:.045,flex:.158,
  detail:1.9,mid:4.78,earth:0x53341f,green:0x978345,gold:0xba884d,
  spread:.89,floor:.232,thin:.126,branched:true
})

export const windrowProfile=Object.freeze({
  ...plantTaxa.hay,
  height:.306,rowSpacing:5.21,spacing:.64,rootGap:.24,flex:.012,detail:3.85,mid:9.7,
  earth:0x53341f,green:0xb68b4b,gold:0xc39958,spread:.031,floor:1,thin:0,
  retention:1,branched:true
})

// An overlapping ring of pale tips catches the light on the lower side.
// A single six-sided silhouette carries the cone beyond picking distance.
function cone(b,h,p,a,r,level,base){
  const skin=h.paint(0x92ad41,0xb6b551,.68,4)
  const tip=h.paint(0xc0d964,0xe3da75,.86,4)
  const mid=p.clone().add(h.vec(0,-r*1.54,0))
  tuft(b,h,mid,r*.89,r*1.59,skin,level,a,6,.29,p)
  for(let j=0;j<12;j++){
    const t=j/12,dir=a+j*golden
    const origin=h.step(p,h.direction(dir),r*(.11+.54*sin(t*PI)),-2.16*r*t)
    const center=h.step(origin,h.direction(dir),r*.407,-.52*r)
    const side=h.across(h.direction(dir)),n=h.direction(dir)
    const k=b.point(origin,n,skin,0,0,.71,p,2,.29,base)
    for(const s of [-1,1]){
      const rim=center.clone().addScaledVector(side,r*s*.511)
      b.point(rim,n.clone().addScaledVector(side,s*.47).normalize(),tip,.56,s,.98,p,2,.29,base)
    }
    const lip=h.step(center,n,t>.61?-.13*r:.068*r,-.519*r)
    for(const s of [-1,1]){
      const rim=lip.clone().addScaledVector(side,r*s*.373)
      b.point(rim,n.clone().addScaledVector(side,s*.47).normalize(),tip,.84,s*.76,1.16,p,2,.29,base)
    }
    const end=h.step(lip,n,-.139*r,-.18*r)
    b.point(end,n.clone().add(h.vec(0,-.52,0)).normalize(),tip,1,0,1.21,p,2,.29,base)
    b.triangle(k,k+1,k+2,2);b.strip(k+3,2,2)
    b.triangle(k+3,k+4,k+5,2)
  }
}

export function hops(b,rng,h,variant,trainingLines){
  const stem=h.paint(0x648330,0x936035,.47),line=h.paint(0x837252,0x725336,.18)
  const leaves=[0x355d2d,0x4a822e,0x689e3c].map(c=>h.paint(c,0x798036,.82,1))
  const bracts=h.paint(0xbece84,0xebd692,.83,3)
  const phase=variant*1.7+rng(),height=hopProfile.height
  const root=h.vec(),top=h.vec(0,height+.04,0)
  if(!trainingLines)b.stalk([root,top],[.009,.008],line,0,3,-.2)
  for(let strand=0;strand<2;strand++){
    const start=phase+strand*PI,steps=34-strand*(3+variant)
    const path=[]
    for(let i=0;i<=steps;i++){
      const a=i*1.17+start
      path.push(h.vec(.029*sin(a),i*height/34,.029*cos(a)))
    }
    b.stalk(path,path.map((_,i)=>.0075-.0034*i/steps),stem,strand,3,-.2)
    for(let i=2;i<=steps;i++){
      const t=i/steps,p=path[i],a=start+i*golden+.44*rng(),d=h.direction(a)
      const reach=(.182+.323*sin(PI*t*.93))*(.64+.47*rng())
      const q=h.step(p,d,reach,.06+.147*cos(a+t))
      const tier=strand||i%4===0?1:0,mark=b.mark()
      b.thread(p,q,.009,a+PI/2,stem,tier,-.2,.43,p)
      const count=strand?3:4
      for(let j=0;j<count;j++){
        const s=j===0?1:j===1?.71:j===2?.48:.31,at=p.clone().lerp(q,s)
        const angle=a+(j===0?0:j%2?1.31:-1.17)
        const k=Math.max(tier,j===0?0:j===1?1:2)
        const size=(1.017+.36*rng())*(1-.29*t)
        if(k===0)b.blade(at,angle,.239*size,-.114*size,.065*size,.228*size,leaves[i%3],0,5,.04,true,.18,true)
        else leafBlade(b,h,at,angle,leaves[(j+i)%3],{reach:.212*size,rise:-.128*size,arch:.081*size,
          width:.129*size,roll:.37*sin(a+j),lobes:2,depth:.54,neck:.21,flare:-.91,
          level:k,steps:8,anchor:k===tier?p:at,birth:.04})
      }
      if(t>.31&&i%3!==1){
        const at=p.clone().lerp(q,.71)
        for(let j=0;j<(strand?1:3);j++){
          const angle=a+j*golden
          const end=h.step(at,h.direction(angle),.038+.026*rng(),-.061-.074*rng())
          const k=Math.max(tier,j?1:0)
          b.thread(at,end,.0047,angle+PI/2,stem,k,.145,.55,at)
          tuft(b,h,end,.014,.013,bracts,k,angle,4,.29)
          cone(b,h,end,angle,.021+.009*rng(),k,k===tier?p:at)
        }
      }
      b.attach(mark,tier,p)
    }
  }
}

export function stubble(b,rng,h,variant){
  const straw=h.paint(0xa08c51,0xe9bb6c,.43)
  const sheath=h.paint(0x877239,0xc2914e,.58,1)
  const core=h.paint(0xe4c884,0xf5df9e,.33,2)
  for(let i=0;i<5;i++){
    const a=variant+i*golden+.48*rng(),d=h.direction(a)
    const p=h.step(h.vec(),d,.009+.019*rng(),-.005)
    const q=h.step(p,d,.019+.036*rng(),.1+.095*rng())
    const level=i<2?0:i<4?1:2
    b.stalk([p,q],[.0042,.0033],straw,level,3,-.19)
    const knee=p.clone().lerp(q,.47)
    b.blade(knee,a+.37,.053+rng()*.076,-.023,.031,.011,sheath,level,2,-.12)
    tuft(b,h,q,.0034,.0019,core,2,a,3,-.19,q)
    const end=h.step(q,d,.004,.006+.013*rng())
    b.thread(q,end,.0049,a+PI*.5,straw,2,-.19,.24,q)
  }
  for(let j=0;j<3;j++){
    const a=variant+j*golden+rng(),d=h.direction(a)
    const p=h.step(h.vec(),d,-.06,.006)
    b.thread(p,h.step(p,d,.192,.005),.0076,a+PI*.5,straw,j?2:1,-.2,.73)
  }
}

// Half-metre bundles run along the swath, overlapping their neighbours.
// Only the two closest tiers add loose, crossed culms and splintered ends.
export function windrow(b,rng,h,variant){
  const hay=[0xb2874e,0xd2ab67,0x987143,0xe4be77].map(c=>h.paint(c,c,.58))
  const width=.507+.059*rng(),height=.239+.054*rng()
  const profile=(x,z)=>height*(1-x*x)*(.962+.049*cos(9*z+variant+2*x))
  const mat=h.paint(0xba8d45,0xc7994e,.49)
  for(let j=0;j<=7;j++){
    const z=(j-3.5)*.136
    let row
    for(let i=0;i<=14;i++){
      const x=(i-7)*.146
      const roll=.012*sin(z*12+variant+i*.7)
      const dip=.66+.34*Math.min(1,(3.5-Math.abs(j-3.5))*1.28)
      const v=h.vec(x*width+.021*sin(z*9+variant),profile(x,z)*dip-.029+roll,z)
      const n=h.vec(x*1.72+.21*sin(i*3),1,.13*sin(z*12)+(1-dip)*Math.sign(z)*2).normalize()
      const k=b.point(v,n,mat,j/7,x,(.44+.56*(1-Math.abs(x)))*(.74+.34*rng()),v,0,-.2)
      if(!i)row=k
    }
    if(j)b.strip(row,15,0)
  }
  for(let i=0;i<296;i++){
    const x=(rng()-.5)*2.21,z=(rng()-.5)*.8
    const p=h.vec(x*width,Math.max(.01,profile(x,z))+.053*rng(),z)
    const a=PI*.5+(rng()-.5)*2.59+(i%2?PI:0),d=h.direction(a)
    const q=h.step(p,d,.088+.306*rng(),0)
    q.y=Math.max(.006,profile(q.x/width,q.z)+.058*rng()-.025)
    const layer=i<42?0:i<136?1:2
    b.thread(p,q,.004+.009*rng(),a+PI/2,hay[i%4],layer,-.2,.72)
    if(i%3===0){
      const tip=h.step(q,h.direction(a+.55*rng()),.072+rng()*.14,(rng()-.36)*.084)
      b.thread(q,tip,.008,a+1.57,hay[(i+1)%4],2,-.2,.31,q)
    }
  }
}
