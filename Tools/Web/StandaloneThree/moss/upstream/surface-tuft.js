// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See LICENSE.txt.
import {Vector3} from 'three'
import {random} from './seed.js'

const V=(...a)=>new Vector3(...a),tau=2*Math.PI
const ray=(a,y=0)=>V(Math.cos(a),y,Math.sin(a))
const step=(p,d,s)=>p.clone().addScaledVector(d,s)

// Centimetre-sized archetypes share their vertices across thousands of
// oriented tufts. The longitudinal axis of a specimen is local +Y.
export function surfaceTuft(name){
  const pos=[],col=[],nor=[],indices=[],rng=random(567)
  function point(p,n,v){
    pos.push(p.x,p.y,p.z)
    n.normalize();nor.push(n.x,n.y,n.z)
    col.push(v,v,v)
    return col.length/3-1
  }
  function leaf(p,tip,width,tone,fold=false){
    const d=tip.clone().sub(p),x=V(-d.z,0,d.x).normalize()
    const mid=p.clone().lerp(tip,.423)
    const n=V().crossVectors(x,d).normalize()
    n.y+=.39;n.normalize()
    const a=point(step(mid,x,-width),step(n,x,-.36),tone*.639)
    const b=point(p,n.clone(),tone*.267)
    const c=point(step(mid,x,width),step(n,x,.36),tone*.816)
    const t=point(tip,n.clone(),tone*1.41)
    if(fold){
      const k=point(step(mid,n,width*.521),n,tone*1.115)
      indices.push(a,b,k,k,b,c,c,t,k,k,t,a)
    }else indices.push(a,b,c,c,t,a)
  }
  function stem(p,q,lo,hi,tone=1){
    const d=q.clone().sub(p).normalize(),u=V(0,0,1).cross(d).normalize(),v=V().crossVectors(d,u)
    // A three-sided terminal shoot ends in one lit vertex.
    const tip=hi?null:point(q,d.clone(),tone*1.41)
    const start=pos.length/3
    for(let i=0;i<3;i++){
      const n=u.clone().multiplyScalar(Math.cos(i*tau/3)).addScaledVector(v,Math.sin(i*tau/3))
      point(step(p,n,lo),n.clone(),tone*.61)
      if(hi)point(step(q,n,hi),n.clone(),tone*1.23)
    }
    for(let i=0;i<3;i++){
      if(!hi){indices.push(start+i,start+(i+1)%3,tip);continue}
      const j=start+i*2,k=start+((i+1)%3)*2
      indices.push(j,k,j+1,j+1,k,k+1)
    }
  }
  function stars(cushion){
    const count=cushion?6:3
    for(let i=0;i<count;i++){
      const th=i*2.399
      const p=ray(th).multiplyScalar(i?.006+.005*rng():0)
      const size=(.78+.51*rng())*(cushion?.0089:.018)
      const leaves=cushion?4:8
      for(let j=0;j<leaves;j++){
        const yaw=th+j*tau/leaves+.173*rng()
        const d=ray(yaw,.67+1.47*rng()).normalize()
        leaf(p,step(p,d,size*(.71+.49*rng())),size*(cushion?.164:.107),1.01+.548*rng(),!cushion&&i===0)
      }
    }
  }
  function feather(){
    for(let i=0;i<3;i++){
      const a=i*2.399+.17
      const axis=ray(a),side=ray(a+Math.PI/2)
      const p=ray(a+.47).multiplyScalar(i?.007:0),s=.026+.014*rng()
      function at(t){
        return step(p,axis,s*t*(.24+.64*t)).add(V(0,s*t*(1.31-.722*t),0))
      }
      const m=at(.481),tip=at(1)
      leaf(p,m,.0011,.652);leaf(m,tip,.00079,1.128)
      for(let j=0;j<5;j++){
        for(const sign of [-1,1]){
          const t=.129+.158*j+(sign+1)*.017
          const base=p.clone().lerp(m,t/.481)
          if(t>.481)base.copy(m).lerp(tip,(t-.481)/.519)
          const apex=step(at(t+.207),side,sign*s*(.103+.152*Math.sin(3*t)))
          leaf(base,apex,s*.042,.9+.58*t)
        }
      }
    }
  }
  function coral(){
    for(let i=0;i<3;i++){
      const a=tau*i/3+.197*rng(),p=ray(a).multiplyScalar(.005)
      p.y=0
      const q=step(p,ray(a,1.71),.007+.005*rng())
      stem(p,q,.00186,.00133,.68)
      for(const sign of [-1,1]){
        const b=a+sign*(.81+.72*rng())
        const joint=step(q,ray(b,1.146),.0073+.003*rng())
        stem(q,joint,.00136,.00109,.876)
        for(const t of [-1,1]){
          const tip=step(joint,ray(b+t*.928,.569+1.174*rng()),.004+.0056*rng())
          stem(joint,tip,.00145,0,1.283)
        }
      }
    }
  }
  function disc(p,r,h,n,cup){
    const core=point(p,V(0,1,0),cup?.194:.576)
    const phase=rng()*tau
    for(let i=0;i<n;i++){
      const a=phase-tau*i/n,b=ray(a),lobe=i%3!==0
      const reach=r*(cup?.81+.294*rng():(lobe?.897:.56)+.262*rng())
      const rim=step(p,b,reach)
      rim.y+=h*(cup?.65+.59*rng():lobe?.48+.74*rng():.164+.444*rng())
      const tilt=b.multiplyScalar(cup?-.781:.239+.216*rng());tilt.y=1
      point(rim,tilt,cup?1.378:lobe?1.05+.236*rng():.592)
    }
    for(let i=0;i<n;i++)indices.push(core,core+1+i,core+1+(i+1)%n)
  }
  function crust(gold){
    // Scalloped lobes, with smaller, darker cups on the golden form.
    for(let i=0;i<4;i++){
      const p=ray(i*2.399).multiplyScalar(.006*i)
      disc(p,.009+.0042*rng(),.0023,15,false)
      if(gold){
        const q=step(p,ray(i*2.399+1),.0032)
        q.y=.00106
        disc(q,.00278+.001*rng(),.00159,7,true)
      }
    }
  }
  switch(name){
    case 'cushionMoss':stars(true);break
    case 'featherMoss':feather();break
    case 'starMoss':stars(false);break
    case 'silverLichen':crust(false);break
    case 'goldenLichen':crust(true);break
    case 'reindeerLichen':coral();break
    default:throw new RangeError('Unknown surface species')
  }
  return {position:Float32Array.from(pos),normal:Float32Array.from(nor),
    color:Float32Array.from(col),index:Uint16Array.from(indices)}
}
