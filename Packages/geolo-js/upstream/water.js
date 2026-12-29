// Signed distance in metres from each vertex to a sloping water surface.
// Positive is dry. The surface follows a centreline of [x,y,z] points, so
// the level can fall along the reach inside a single batch of stones. `up`
// is the local vertical when the host rotates a site into world space.
export function waterDistance(positions,{line,up=[0,1,0]}) {
  if(!Array.isArray(line)||!line.length||!line.every(p=>p.length===3&&p.every(Number.isFinite)))throw RangeError('Water needs a line of XYZ points')
  const l=Math.hypot(...up)
  if(!(l>0))throw RangeError('Invalid up vector')
  const [a,b,c]=up.map(v=>v/l),out=new Float32Array(positions.length/3)
  const segments=line.slice(0,-1).map((p,k)=>{
    const q=line[k+1],d=[q[0]-p[0],q[1]-p[1],q[2]-p[2]],rise=d[0]*a+d[1]*b+d[2]*c
    const e=[d[0]-rise*a,d[1]-rise*b,d[2]-rise*c]
    return {p,e,rise,length:e[0]**2+e[1]**2+e[2]**2}
  })
  if(!segments.length)segments.push({p:line[0],e:[0,0,0],rise:0,length:0})
  for(let j=0;j<out.length;j++) {
    let best=Infinity
    for(const {p,e,rise,length} of segments) {
      const x=positions[3*j]-p[0],y=positions[3*j+1]-p[1],z=positions[3*j+2]-p[2]
      const h=x*a+y*b+z*c,u=x-h*a,v=y-h*b,w=z-h*c
      const t=length?Math.max(0,Math.min(1,(u*e[0]+v*e[1]+w*e[2])/length)):0
      const d=(u-t*e[0])**2+(v-t*e[1])**2+(w-t*e[2])**2
      if(d<best){best=d;out[j]=h-t*rise}
    }
  }
  return out
}
