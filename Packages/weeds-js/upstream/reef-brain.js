// Build a small tree on a hemisphere and walk both sides of each edge.
// Its boundary is a single closed maze, with no seam across the crown.
function labyrinth(vec,rng,turn,macro){
  const rows=macro?[6,11,16,20,22]:[6,11,16]
  const graph=[{p:vec(0,1,0),links:[]}]
  let parents=graph.slice()
  for(const [j,count] of rows.entries()){
    const ring=[],phase=rng()*turn
    for(let i=0;i<count;i++){
      const a=phase+turn*(i+.22*(rng()-.5))/count
      const t=(macro?.279:.445)*(j+1)+.05*(rng()-.5)
      const p=vec(Math.cos(a)*Math.sin(t),Math.cos(t),Math.sin(a)*Math.sin(t))
      const q={p,links:[]}
      const parent=i&&rng()<.58?ring[i-1]:
        parents.reduce((u,v)=>u.p.dot(p)>v.p.dot(p)?u:v)
      parent.links.push(q)
      q.links.push(parent)
      ring.push(q)
    }
    parents=ring
    graph.push(...ring)
  }
  const route=[],start=graph[0]
  let from=start,to=start.links[0]
  const width=macro?.068:.129
  // Each walk ends after exactly two passes through every edge.
  for(let i=0;i<2*(graph.length-1);i++){
    const n=to.p,x=from.p.clone().addScaledVector(n,-from.p.dot(n)).normalize()
    const y=n.clone().cross(x)
    let arc=turn,next=from
    for(const node of to.links){
      if(node===from)continue
      const a=Math.atan2(node.p.dot(y),node.p.dot(x))
      const gap=a>0?a:a+turn
      if(gap<arc){arc=gap;next=node}
    }
    route.push(n.clone().add(from.p).normalize().addScaledVector(y,width).normalize())
    const point=(a,r)=>route.push(n.clone().addScaledVector(x,r*Math.cos(a))
      .addScaledVector(y,r*Math.sin(a)).normalize())
    if(arc<=Math.PI){
      point(arc/2,width/Math.max(.63,Math.sin(arc/2)))
    }else{
      const k=Math.ceil((arc-Math.PI)/1.13)
      for(let j=0;j<=k;j++)point(Math.PI/2+(arc-Math.PI)*j/k,width)
    }
    from=to
    to=next
  }
  return route
}

// Round the turns, then space the samples by arc length. Distance tiers
// follow exactly the same track even around a very short hairpin.
function curve(nodes){
  for(let i=0;i<3;i++)nodes=nodes.flatMap((p,j)=>{
    const q=nodes[(j+1)%nodes.length]
    return [.23,.77].map(t=>p.clone().lerp(q,t).normalize())
  })
  let length=0
  const ends=nodes.map((p,i)=>length+=p.distanceTo(nodes[(i+1)%nodes.length]))
  return count=>{
    let k=0
    return Array.from({length:count},(_,i)=>{
      const s=i*length/count
      while(s>ends[k])k++
      const start=k?ends[k-1]:0
      return nodes[k].clone().lerp(nodes[(k+1)%nodes.length],(s-start)/(ends[k]-start)).normalize()
    })
  }
}

export function brainShape(b,rng,{vec,turn,paint,leaf},variant,compact,macro=false){
  const origin=vec(),phase=rng()*turn
  const root=paint(0x453731,0x69391e,.122,leaf)
  const base=paint([0x576a3d,0x80483b,0x1e6650][variant],0x725742,.19,leaf)
  const ribs=paint([0xce993e,0xd66a35,0x36bc84][variant],0xe39636,.26,leaf)
  const lip=paint([0xffdb69,0xffb450,0x91f58b][variant],0xffda73,.34,leaf)
  const radius=vec(.171+.008*rng(),.155+.006*rng(),.152+.012*rng())
  const face=level=>(i,j,k)=>b.triangle(i,j,k,level)
  function vertex(n,lift,normal,tint,shade,level){
    const lobe=1+.054*Math.sin(6*n.x+phase)*Math.cos(3*n.z-1.6)+.032*Math.sin(5*n.z+2*n.y)
    const p=n.clone().multiply(radius).multiplyScalar(lobe).addScaledVector(n,lift)
    p.y-=.003
    return b.point(p,normal,tint,.5+.48*n.x,n.z,shade,origin,level,-.2)
  }
  function shell(cols,rows,level,emit,coarse){
    const point=(a,t)=>{
      const n=vec(Math.cos(a)*Math.sin(t),Math.cos(t),Math.sin(a)*Math.sin(t))
      const m=Math.sin(n.x*21+Math.sin(9*n.z+phase)*1.7)
      const tint=n.y<.03?root:coarse&&m>-.35?ribs:base
      return vertex(n,coarse&&!compact?-.0105:0,n,tint,.64+.35*n.y+.135*m,level)
    }
    const pole=point(0,0)
    let prev
    for(let j=1;j<=rows;j++){
      const row=Array.from({length:cols},(_,i)=>point(turn*i/cols,.25*turn*j/rows))
      for(let i=0;i<cols;i++){
        const k=(i+1)%cols
        if(!prev)emit(pole,row[k],row[i])
        else{
          emit(prev[i],prev[k],row[i])
          emit(prev[k],row[k],row[i])
        }
      }
      prev=row
    }
  }
  if(compact){shell(9,3,0,face(0),true);return}
  // Smooth in arc length as well as by angle. This keeps the two lips
  // apart all the way through a tight return.
  // A coarser control line rounds each return over a longer arc
  // on the game mesh without adding triangles to the final fold.
  let line=curve(labyrinth(vec,rng,turn,macro))(macro?576:162)
  for(let pass=0;pass<6;pass++){
    line=line.map((p,i)=>{
      const a=line[(i+line.length-1)%line.length],z=line[(i+1)%line.length]
      return p.clone().multiplyScalar(3).add(a).add(z).normalize()
    })
  }
  const scan=curve(line)
  function fold(count,section,level){
    const path=scan(count)
    const band=path.map((n,i)=>{
      const tangent=path[(i+1)%count].clone().sub(path[(i+count-1)%count])
      const side=n.clone().cross(tangent).normalize()
      const rhythm=.5+.5*Math.cos(3.21*i+phase+.62*Math.sin(5.33*i))
      const prev=path[(i+count-1)%count],next=path[(i+1)%count]
      const bend=prev.clone().add(next).addScaledVector(n,-2).length()/Math.max(.0001,n.distanceToSquared(next))
      const taper=Math.max(macro?.54:.68,Math.min(1,(macro?13:19)/bend))
      const breadth=(macro?.055:.116)*taper*(1+.085*Math.sin(9*n.x+11*n.z+phase))
      return section.map(([offset,lift,s,tint])=>{
        const dir=n.clone().addScaledVector(side,offset*breadth).normalize()
        const normal=dir.clone().addScaledVector(side,s).normalize()
        const light=(.71+.36*dir.y)*(.76+.4*rhythm)
        return vertex(dir,lift*(.9+.15*rhythm),normal,tint,light,level)
      })
    })
    for(let i=0;i<count;i++){
      const a=band[i],z=band[(i+1)%count]
      for(let j=1;j<a.length;j++){
        b.triangle(a[j-1],z[j-1],a[j],level)
        b.triangle(a[j],z[j-1],z[j],level)
      }
    }
  }
  if(macro){
    shell(44,12,2,face(2),false)
    fold(608,[[-1,-.003,-1.7,base],[-.77,.005,-1.1,ribs],[-.46,.0085,0,lip],
      [-.14,.006,.76,ribs],[.14,.006,-.76,ribs],[.46,.0085,0,lip],[.77,.005,1.1,ribs],[1,-.003,1.7,base]],2)
  }else{
    shell(16,4,0,b.coarseTriangle,true)
    fold(94,[[-.74,-.007,-.4,base],[.74,-.007,.4,base]],1)
    shell(24,5,2,face(2),false)
    fold(184,[[-1,-.003,-1.72,base],[0,.007,0,lip],[1,-.003,1.72,base]],2)
  }
}
