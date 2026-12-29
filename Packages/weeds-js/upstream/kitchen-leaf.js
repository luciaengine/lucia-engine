// A curved leaf grows about its own petiole. The close sheet is a subdivision
// of the distance mesh. Its new points settle on the actual coarse edges,
// including the diagonal of each quad, before changing the draw range.
const {sin,cos,PI:pi}=Math

// Keep the low spreading fan and the youngest, tallest leaf in every
// distance tier. Additional leaves fill the spaces between these landmarks.
export function crownTier(i,count){
  if(i<3||i===count-1)return 0
  if(i===count-2)return 1
  return i%3===0?2:i%3===1?0:1
}

export function leafBlade(b,h,base,angle,mat,options){
  const {reach,rise,arch,width,bow=0,roll=0,cup=.18,ripple=.13,lobes=0,depth=.25,
    fullness=.65,flare=.4,level=0,birth=.1,compact=false,steps=8,cols=5,
    joint=base,anchor:origin=joint,neck=.082,vein=.1,tipCurl=0,pucker=0,rounded=false,frill=0,
    outline,rib}=options
  const forward=h.direction(angle),right=h.across(forward)
  const rows=compact?3:level===1?Math.max(4,Math.round(steps*(rounded?.741:.5))):steps
  const count=compact?2:level===1?(cols+1)/2:cols
  const phase=angle*3.1+roll
  const points=[]
  for(let j=0;j<=rows;j++){
    const u=j/rows,t=compact||outline?u:rounded?.156*u+.422*(1-cos(pi*u)):u*.6+.2*(1-cos(pi*u))
    const lift=sin(pi*t)
    const span=reach*t*(.69+.31*t)+tipCurl*t*(1-t)
    const along=reach*(.69+.62*t)+tipCurl*(1-2*t)
    const slope=rise+4*arch*(1-2*t)
    const p=h.step(base,forward,span,rise*t+4*arch*t*(1-t),bow*t*t)
    const normal=h.vec(-slope*forward.x,along,-slope*forward.z).normalize()
    const turn=roll*t+.13*lift*sin(phase+2.7*t)
    const side=right.clone().multiplyScalar(cos(turn)).addScaledVector(normal,sin(turn))
    const up=normal.multiplyScalar(cos(turn)).addScaledVector(right,-sin(turn))
    const station=outline?t*(outline.length-1):0,lo=Math.floor(station)
    const spanWidth=width*(outline?
      outline[lo]+((outline[lo+1]??outline[lo])-outline[lo])*(station-lo):
      neck*(1-t)+.014*t+lift**fullness*(1+flare*(t-.5)))
    for(let i=0;i<count;i++){
      const s=rib&&count===7?ribSpacing[i]:i*2/(count-1)-1,e=Math.abs(s)
      const lobe=lobes?depth*(.5+.5*cos(t*lobes*2*pi+.35*s+.15*phase))**2*(1-t**4):0
      const wave=ripple*(.77*sin(t*21+phase+4*s)+.47*sin(t*33+phase*2-3*s))*(compact?.377:1)
      const edge=wave*e**3
      const shape=1-lobe+.24*edge+.059*sin(t*6+phase)*s
      const pleat=pucker*sin(t*34+phase+5*s)*sin(s*8-2.8*t)*lift
      const fold=cup*e*e+edge+vein*(1-e)**3+pleat
      const pos=p.clone().addScaledVector(side,s*spanWidth*shape)
        .addScaledVector(up,spanWidth*fold)
      const face=up.clone().addScaledVector(side,s*(.19-cup*1.93)-2.36*s*edge)
        .addScaledVector(forward,e*e*wave*.65+pleat).normalize()
      const light=(.731+.303*t+.112*e+.173*(1-e)**5+.16*edge+.24*pleat+.027*cos(8*t+phase))*
        (compact?1.013:1)
      points.push({pos,face,t,s,light,tone:rib&&e===0?rib:mat})
    }
  }
  const first=b.mark()
  leafGrid(b,mat,rows,count,points,joint,level,birth,compact,origin)
  if(frill&&!compact){
    // The crinkled return on kale leaves emerges from the exact folded
    // margin. No extra silhouette vertices survive in the field view.
    for(const dir of [-1,1]){
      let prev,fold
      for(let j=0;j<=rows;j++){
        const k=j*count+(dir<0?0:count-1),{pos,face,t}=points[k]
        const hinge=level===2?origin:level===0&&j%2?
          points[k-count].pos.clone().lerp(points[k+count].pos,.5):pos
        const side=pos.clone().sub(points[k-dir].pos).normalize()
        const extent=frill*(.07+.89*sin(pi*t)**.5)
        const wav=sin(phase+2.32*j+dir)
        const uv=dir*(.967+.029*wav)
        const edge=pos.clone().addScaledVector(side,extent*(.831-.239*wav)).addScaledVector(face,extent*.699*wav)
        const id=b.point(edge,face.clone().addScaledVector(side,.738*wav).normalize(),mat,t,uv,
          1.073+.269*wav,joint,2,birth,hinge)
        if(j){
          const middle=pos.clone().lerp(points[k-count].pos,.5)
            .addScaledVector(side,extent*(1.36+.32*wav)).addScaledVector(face,extent*(.875-.414*wav))
          const lip=b.point(middle,face.clone().addScaledVector(side,-.547).normalize(),mat,
            t-.5/rows,uv,1.336-.174*wav,joint,2,birth,fold.clone().lerp(hinge,.5))
          b.triangle(first+k-count,prev,lip,2)
          b.triangle(first+k-count,lip,first+k,2)
          b.triangle(first+k,lip,id,2)
        }
        prev=id;fold=hinge
      }
    }
  }
}

const ribSpacing=[-1,-.616,-.068,0,.068,.616,1]

export function leafGrid(b,mat,rows,count,points,joint,level,birth,compact,origin=joint){
  const refine=!compact&&level===0
  for(let j=0;j<=rows;j++)for(let i=0;i<count;i++){
    const k=j*count+i,{pos,face,t,s,light}=points[k]
    let anchor
    if(refine&&((i|j)&1)){
      const diagonal=(j%2)*count-i%2
      anchor=points[k-diagonal].pos.clone().lerp(points[k+diagonal].pos,.5)
    }
    const v=b.point(pos,face,points[k].tone??mat,t,s,light,joint,compact?0:anchor?2:level,birth,anchor??origin)
    if(i===count-1&&j)b.strip(v-count+1,count,refine?2:compact?0:level)
    if(refine&&j&&i&&!((i|j)&1)){
      const above=v-2*count
      b.coarseTriangle(above-2,above,v-2)
      b.coarseTriangle(v-2,above,v)
    }
  }
}
