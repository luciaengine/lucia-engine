// Deposit leaf area and read sky light at the same point on the shoot.
export function sampleShoot(sample,[,x,y,z,yaw,pitch],deposit=false){
  const spread=.48*Math.sin(pitch)
  return sample(x+spread*Math.sin(yaw),y+.48*Math.cos(pitch),z+spread*Math.cos(yaw),deposit)
}

// Static diffuse visibility. Splat the projected area of each spray,
// then integrate optical depth from the 26 neighbours of a lattice cell.
// Each sweep visits a cell only after its upstream neighbour. Only the
// interpolated visibility at a shoot or wood vertex survives batching.
export function crownLight(tree,form,instances=tree.instances){
  if(!tree.leafCount)return ()=>1
  const side=36,plane=side*side,count=plane*side
  const step=1.38*tree.height/(side-2)
  const density=new Float32Array(count),sky=new Float32Array(count),path=new Float32Array(count)
  const area=(form.arms??4)*8*(form.fingers??1)*form.leaf[2]*((form.leaf[0]+form.leaf[1])*.5)**2
  // The average oblique blade presents about half its face to a ray.
  const extinction=.34*area/(step*step)
  // Five overlapping lobes compress the upper 17 optical paths. Interpolate
  // transmittance, so that a small clear opening still admits direct light.
  const beams=form.summerOak?Array.from({length:5},()=>new Float32Array(count)):null
  const weights=new Float64Array(5)
  function sample(x,y,z,deposit=false,field=sky){
    x=x/step+side*.5
    y=y/step+2
    z=z/step+side*.5
    const a=Math.floor(x),b=Math.floor(y),c=Math.floor(z)
    if(a<0||b<0||c<0||a>=side-1||b>=side-1||c>=side-1)return 1
    x-=a;y-=b;z-=c
    let value=0
    for(let i=0;i<8;i++){
      const index=a+(i&1)+(b+((i>>1)&1))*side+(c+(i>>2))*plane
      const w=(i&1?x:1-x)*(i&2?y:1-y)*(i&4?z:1-z)
      if(deposit)density[index]+=w*extinction
      else value+=w*field[index]
    }
    return value
  }
  for(const instance of instances)sampleShoot(sample,instance,true)
  let sum=0
  for(let dz=-1;dz<=1;dz++)for(let dy=-1;dy<=1;dy++)for(let dx=-1;dx<=1;dx++){
    if(!dx&&!dy&&!dz)continue
    const length=Math.hypot(dx,dy,dz),offset=dx+side*dy+plane*dz
    const weight=dy>0?1:dy===0?.42:.12
    const sun=beams&&dy>=0
    const lobe=sun?[dx,-dx,dz,-dz,dy].map(v=>Math.max(0,v/length)**6):null
    if(sun)for(let k=0;k<5;k++)weights[k]+=lobe[k]
    sum+=weight
    for(let j=0;j<count;j++){
      const i=offset>0?count-j-1:j
      const x=i%side,y=Math.floor(i/side)%side,z=Math.floor(i/plane)
      const outside=x+dx<0||x+dx>=side||y+dy<0||y+dy>=side||z+dz<0||z+dz>=side
      const upstream=outside?0:path[i+offset]
      const local=density[i]*length
      path[i]=upstream+local
      const clear=Math.exp(-upstream-.45*local)
      sky[i]+=weight*clear
      if(sun)for(let k=0;k<5;k++)beams[k][i]+=lobe[k]*clear
    }
  }
  for(let i=0;i<count;i++)sky[i]/=sum
  if(beams)sample.sun=beams.map((field,k)=>{
    for(let i=0;i<count;i++)field[i]/=weights[k]
    return (x,y,z)=>sample(x,y,z,false,field)
  })
  return sample
}

// Projected solid angle of nearby crowns, approximated in ellipsoid
// coordinates. Placement transforms are static, so this is paid once.
export function crownVolumes(rows,trees,frames){
  for(const row of rows){
    const tree=trees[row.tree]
    if(!tree.leafCount)continue
    let lo=Infinity,hi=-Infinity,r2=0
    for(const [,x,y,z] of frames?.[row.tree].instances??tree.instances){
      lo=Math.min(lo,y);hi=Math.max(hi,y);r2=Math.max(r2,x*x+z*z)
    }
    const width=(Math.sqrt(r2)+.55)*row.scale
    const height=((hi-lo)*.5+.55)*row.tall*row.scale
    row.volume={x:row.root.x,y:row.root.y+(hi+lo)*.5*row.tall*row.scale,z:row.root.z,width,height}
  }
  for(const row of rows){
    row.nearby=[]
    for(const other of rows){
      const v=other.volume
      if(v&&other!==row&&row.root.distanceTo(other.root)<3*v.width+row.half)row.nearby.push(v)
    }
  }
}

export function neighbourSky(nearby,x,y,z){
  let depth=0
  for(let i=0;i<nearby.length;i++){
    const v=nearby[i],a=(x-v.x)/v.width,b=(y-v.y)/v.height,c=(z-v.z)/v.width
    const d=a*a+b*b+c*c
    depth+=Math.max(0,1/(.4+d)-.09)*Math.max(0,1-.75*b)
  }
  return Math.exp(-.29*depth)
}
