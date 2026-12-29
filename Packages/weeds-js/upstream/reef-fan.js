// A gently folded sea fan. The large veins run through every distance
// band. Smaller branches rejoin their neighbours in a staggered lattice.
const pi=Math.PI
const mix=(a,b,t)=>({kind:a.kind,thin:a.thin+(b.thin-a.thin)*t,
  a:a.a.clone().lerp(b.a,t),b:a.b.clone().lerp(b.b,t)})

export function seaFanShape(b,rng,{vec,direction,turn,paint,leaf},variant,compact,macro=false){
  const origin=vec(),up=vec(0,1,0)
  const front=direction(pi/2+.64*(rng()-.5)),side=up.clone().cross(front)
  const phase=rng()*turn,flip=rng()>.5?1:-1
  const height=[.394,.459,.505][variant]*(.97+.052*rng())
  const width=.237+.03*rng()
  const plum=paint(0x501632,0x651737,.19,leaf)
  const mid=paint([0xc4265d,0xaf1656,0xdc3924][variant],0xe04b35,.33,leaf)
  const blush=paint([0xfc7497,0xf264b7,0xff8448][variant],0xffac61,.45,leaf)
  const tip=paint(0xffcec1,0xffdc94,.5,leaf)
  const tone=t=>t<.39?mix(plum,mid,t/.39):mix(mid,blush,(t-.39)/.61)
  const face=level=>(i,j,k)=>b.triangle(i,j,k,level)
  const foot=.043
  function node(u,t){
    const lobe=.049*Math.sin(6*u+phase)+.038*Math.cos(12*u+phase)+.03*Math.sin(28*u)
    const rim=(height-foot)*(1-.337*u*u+.058*flip*u+lobe)
    const spread=t*(1.68-.68*t)
    const sway=.013*Math.sin(5.3*t+phase+u*5)+.004*Math.sin(11*u-8*t)
    const x=width*spread*u+t*(sway+.041*flip*(1-u*u))
    const y=foot+t*(rim+.018*Math.sin(5*t+u*4+phase))
    const z=t*(.041*Math.sin(u*4+phase+t*2)+.019*Math.cos(8*u-2.1*t)+.014*Math.sin(13*u+3*t))
    return {p:side.clone().multiplyScalar(x).addScaledVector(up,y).addScaledVector(front,z),t}
  }
  function vein(nodes,width,level,emit,roll){
    let prev
    for(let i=0;i<nodes.length;i++){
      const {p,t}=nodes[i]
      const dir=nodes[Math.min(i+1,nodes.length-1)].p.clone().sub(nodes[Math.max(i-1,0)].p)
      const normal=front.clone().addScaledVector(side,.4*Math.sin(7*t+roll)).normalize()
      const edge=dir.cross(normal).normalize()
      const w=width*(1.23-.67*t)*(.94+.16*Math.sin(3*roll+9*t))
      const c=tone(t),light=(.83+.28*t)*(1+.115*Math.sin(2*roll+11*t))
      const row=[-1,1].map(s=>b.point(p.clone().addScaledVector(edge,w*s),
        normal.clone().addScaledVector(edge,.56*s).normalize(),c,t,s,light,origin,level,-.2))
      if(prev){
        emit(prev[0],prev[1],row[0])
        emit(row[0],prev[1],row[1])
      }
      prev=row
    }
  }

  // The foot has volume even when the fan is seen edge on.
  const sides=compact?4:6
  const base=[],neck=[]
  for(let i=0;i<sides;i++){
    const n=direction(turn*i/sides)
    base.push(b.point(n.clone().multiplyScalar(.016+.004*Math.cos(3*i)),n,plum,0,0,.54,origin,0,-.2))
    neck.push(b.point(n.clone().multiplyScalar(.008).addScaledVector(up,foot+.008),n,plum,.08,0,.96,origin,0,-.2))
  }
  for(let i=0;i<sides;i++){
    const j=(i+1)%sides
    b.triangle(base[i],neck[i],base[j],0)
    b.triangle(neck[j],base[j],neck[i],0)
  }
  const main=compact?4:6
  const spokes=Array.from({length:main+1},(_,i)=>{
    const u=i*2/main-1
    const path=(compact?[0,.56,1]:macro?Array.from({length:13},(_,j)=>j/12):[0,.25,.5,.75,1]).map(t=>node(u,t))
    vein(path,compact?.011:macro?.00634:.0078,0,face(0),phase+i)
    return path
  })
  // Anchor the bridges to the exact vertices of the previous tier.
  for(let j=1;!macro&&j<spokes[0].length;j++){
    vein(spokes.map(path=>path[j]),compact?.008:.0045,0,compact?face(0):b.coarseTriangle,phase+j)
  }
  if(compact)return

  function along(path,t){
    const f=t*(path.length-1),k=Math.min(path.length-2,Math.floor(f))
    return {p:path[k].p.clone().lerp(path[k+1].p,f-k),t}
  }
  const fine=macro?7:4,steps=macro?29:11,cols=main*fine
  const lattice=[]
  function sample(i,j){
    const col=i%fine,axis=Math.floor(i/fine)
    const u=2*i/cols-1,t=.25+.75*j/steps
    if(!col)return along(spokes[axis],t)
    const rim=j===steps,seed=phase+5.73*i+3.4*j
    const stagger=.34*Math.sin(pi*.5*(2*j+i)+phase)+.15*Math.sin(seed)
    const s=t+(rim?.017:.19/steps)*Math.sin(4.01*i+3.48*j+phase)
    const end=node(u+1.48*stagger/cols,Math.min(1,s))
    // The finer veins emerge from a fork and meet again, keeping small
    // openings at the base instead of overlapping horizontal bars.
    if(!j)return along(spokes[axis+(col>=fine/2?1:0)],t)
    const a=along(spokes[axis],t),z=along(spokes[axis+1],t)
    const w=col/fine
    const warp=a.p.lerp(z.p,w+stagger/fine).lerp(end.p,.54)
    return {p:warp,t:s}
  }
  for(let i=0;i<=cols;i++){
    const path=Array.from({length:steps+1},(_,j)=>sample(i,j))
    lattice.push(path)
    if(i%fine){
      const large=i%fine===Math.ceil(fine/2)
      const level=large?1:2
      vein(path,large?.004:macro?.00224:.00332,level,face(level),i+phase)
    }
  }
  // Alternate junctions between pairs of neighbouring rows. Broken
  // cross-veins make small and large pores within the same fan.
  for(let j=1;j<=steps;j++){
    const line=lattice.map((path,i)=>path[j===steps?j:Math.min(steps,j+((i+j)%3===1?1:0))])
    const level=j===steps&&!macro?1:2
    vein(line,macro?.00216:.00315,level,face(level),j+phase)
  }
  if(!macro){
    for(let i=0;i<cols;i++)for(let j=2+i%3;j<steps;j+=4)
      vein([lattice[i][j],lattice[i+1][j+1]],.00246,2,face(2),phase+j+i)
    return
  }

  // A second, offset network tapers into the open cells. The polyp
  // clusters sprout directly from the same nodes as the lattice.
  for(let i=0;i<cols;i++)for(let j=1;j<steps;j++){
    if(rng()<.42)vein([lattice[i][j],lattice[i+1][j+1]],.00165,2,face(2),phase+i+j)
    if(rng()>.234)continue
    const {p,t}=lattice[i][j]
    const normal=front.clone().addScaledVector(side,.48*Math.sin(i+phase)).normalize()
    const size=.0018+.00168*rng()
    const top=b.point(p.clone().addScaledVector(normal,size),normal,tip,t,0,1.08,origin,2,-.2)
    const circle=[]
    for(let k=0;k<8;k++){
      const a=turn*k/8+i
      const ray=up.clone().multiplyScalar(Math.cos(a)).addScaledVector(side,Math.sin(a))
      const v=p.clone().addScaledVector(ray,size*(k%2?1:.64))
      const n=normal.clone().addScaledVector(ray,.67).normalize()
      circle.push(b.point(v,n,k%2?blush:tip,t,Math.cos(a),.92,origin,2,-.2))
    }
    for(let k=0;k<8;k++)b.triangle(top,circle[k],circle[(k+1)%8],2)
  }
}
