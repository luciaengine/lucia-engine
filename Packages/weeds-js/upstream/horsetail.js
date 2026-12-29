// The pale summer stem carries dark collars and a succession of green
// whorls. Every range takes its branches from the same phyllotaxis.
const tau=2*Math.PI

function shoot(b,rng,h,variant,compact){
  const {vec,direction,across,paint}=h
  const height=[1.52,1.45,1.58][variant],phase=variant*2.39+tau*rng()
  const stem=paint(0xb9c885,0xc0a364,.34),collar=paint(0x443222,0x472a1d,.16)
  const greens=[0x639531,0x7ca837,0x93b847,0xabc555].map(c=>paint(c,0xa38937,.67,1))
  const d=direction(phase),rows=19+variant,lean=(rng()-.5)*.136
  const axis=Array.from({length:rows+1},(_,i)=>{
    const t=i/rows
    return h.step(vec(),d,lean*t*t,height*t-.008,.021*Math.sin(t*5+phase)*t)
  })
  const r=t=>.0156-.011*t
  const path=compact?axis.filter((p,i)=>i%4===0||i===rows):axis
  b.stalk(path,path.map(p=>r(p.y/height)),stem,0,compact?3:6)
  for(let i=2;i<rows;i++){
    const t=i/rows,o=axis[i],radius=r(t)*1.31
    if(!compact){
      const base=o.clone().add(vec(0,-.011,0)),rim=o.clone().add(vec(0,.008,0))
      b.stalk([base,rim],[radius*.78,radius],collar,0,5)
      for(let j=0;j<7;j++){
        const d=direction(j*tau/7+i*2.1),n=across(d)
        const p=rim.clone().addScaledVector(d,radius*.84)
        const k=b.point(p.clone().addScaledVector(n,-.0046),d,collar,0,-1,.88,o,2,-.2)
        b.point(p.clone().addScaledVector(n,.0046),d,collar,0,1,.88,o,2,-.2)
        b.point(p.addScaledVector(d,.0031).add(vec(0,.013,0)),d,collar,1,0,1.17,o,2,-.2)
        b.triangle(k,k+1,k+2,2)
      }
    }
    const crown=Math.sin(Math.PI*(t*.932+.068))**.81
    const radiusAt=(.065+.212*crown)*(.93+.14*rng())
    const count=Math.round(4+4*crown)*3
    for(let j=0;j<count;j++){
      const a=phase+i*2.39996+tau*(j+(rng()-.5)*.51)/count
      const length=radiusAt*(.79+.31*rng())
      const rise=length*(.062+.91*t**1.5+(rng()-.5)*.45)
      const bow=length*(.16+.13*rng())
      const side=length*(rng()-.5)*.21
      const level=(j+i)%3
      if(compact&&(level||i%2===0))continue
      const tier=compact?0:level
      const dir=direction(a),s=across(dir),base=o.clone().addScaledVector(dir,r(t)*.61)
      const mat=greens[Math.min(3,Math.floor(t*2.7+.51+.41*Math.cos(a*2+i)))]
      const birth=.02+.34*t,w=(compact?.024:level?.0057:.0087)*(1-.32*t)
      const lean=vec(-dir.x*rise/length,1,-dir.z*rise/length).normalize()
      const cross=s.clone().multiplyScalar(.76).addScaledVector(lean,j%2?.65:-.65)
      const n=vec().crossVectors(cross,dir.clone().add(vec(0,rise/length,0))).normalize()
      const end=h.step(base,dir,length,rise,side)
      const bend=h.step(base,dir,length*.49,.56*rise+.34*bow,side*.43)
      const k=b.point(base,n,mat,0,0,.68,base,tier,birth)
      b.point(end,n,mat,1,0,1.28,base,tier,birth)
      const seam=b.point(bend.clone().addScaledVector(n,w*.43),n,mat,.47,0,1.1,base,tier,birth)
      for(const sign of [-1,1]){
        const face=n.clone().addScaledVector(cross,.41*sign).normalize()
        const p=bend.clone().addScaledVector(cross,sign*w*.91)
        const edge=b.point(p,face,mat,.47,sign,.95,base,tier,birth)
        if(compact)b.triangle(k,seam,edge,0)
        else{
          const q=base.clone().addScaledVector(cross,sign*w)
          const root=b.point(q,face,mat,0,sign,.69,base,tier,birth)
          b.triangle(k,root,edge,tier);b.triangle(k,seam,edge,tier)
        }
        b.triangle(seam,edge,k+1,tier)
      }
    }
  }
}

export function horsetailShape(b,rng,h,variant){
  shoot(b,rng,h,variant,false)
}

export function horsetailStand(b,rng,h,variant){
  shoot(b,rng,h,variant,true)
}
