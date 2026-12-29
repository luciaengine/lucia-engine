// Edge contractions can turn a blunt remnant into a fin, even when both
// incident faces still wind correctly. Keep the topology and round only
// the sharp one-rings on the final, compact surface.
const next=k=>k%3===2?k-2:k+1
const prev=k=>k%3===0?k+2:k-1

export function weatherEdges({positions:p,indices:i},cell,cut,bounds,locked=[]) {
  const count=p.length/3,head=new Int32Array(count).fill(-1),link=new Int32Array(i.length)
  const normal=new Float32Array(i.length),pressure=new Float32Array(count)
  const travel=new Float32Array(count)
  for(let k=0;k<i.length;k++){link[k]=head[i[k]];head[i[k]]=k}
  for(let v=0;v<count;v++) {
    for(let d=0;d<3;d++)if(p[3*v+d]===bounds.min[d]||p[3*v+d]===bounds.max[d])travel[v]=Infinity
    if(cut&&p[3*v+2]<1e-6)travel[v]=Infinity
  }

  // Both sides of a fracture share these coordinates.
  for(const v of locked)travel[v]=Infinity

  // Check each move against the current positions of the other two
  // corners. Reject a fold-over or a collapse to a near-zero area.
  function safe(v,dx,dy,dz) {
    for(let k=head[v];k!==-1;k=link[k]) {
      const a=3*v,b=3*i[next(k)],c=3*i[prev(k)]
      const x=p[c]-p[b],y=p[c+1]-p[b+1],z=p[c+2]-p[b+2]
      const u=p[a]-p[b],w=p[a+1]-p[b+1],t=p[a+2]-p[b+2]
      const X=y*t-z*w,Y=z*u-x*t,Z=x*w-y*u
      const U=X+y*dz-z*dy,V=Y+z*dx-x*dz,W=Z+x*dy-y*dx
      const dot=X*U+Y*V+Z*W,old=X*X+Y*Y+Z*Z,area=U*U+V*V+W*W
      if(area<Math.max(1e-14,.035*old)||dot<=0||dot*dot<.18*area*old)return false
    }
    return true
  }
  for(let round=0;round<3;round++) {
    pressure.fill(0)
    for(let k=0;k<i.length;k+=3) {
      const a=3*i[k],b=3*i[k+1],c=3*i[k+2]
      const x=p[b]-p[a],y=p[b+1]-p[a+1],z=p[b+2]-p[a+2]
      const u=p[c]-p[a],w=p[c+1]-p[a+1],t=p[c+2]-p[a+2]
      const X=y*t-z*w,Y=z*u-x*t,Z=x*w-y*u
      const s=1/Math.sqrt(X*X+Y*Y+Z*Z+1e-30)
      normal[k]=X*s;normal[k+1]=Y*s;normal[k+2]=Z*s
    }
    for(let k=0;k<i.length;k++) {
      const a=i[k],b=i[next(k)]
      if(a>b)continue
      for(let j=head[b];j!==-1;j=link[j])if(i[next(j)]===a){
        const A=k-k%3,B=j-j%3
        const dot=normal[A]*normal[B]+normal[A+1]*normal[B+1]+normal[A+2]*normal[B+2]
        const amount=(-dot-.34)*.89
        if(amount>0) {
          pressure[a]=Math.max(pressure[a],amount)
          pressure[b]=Math.max(pressure[b],amount)
        }
        break
      }
    }
    let changed=false
    for(let v=0;v<count;v++) {
      if(travel[v]>=cell*1.64)continue
      const a=3*v
      let x=0,y=0,z=0,N=0,X=0,Y=0,Z=0,length=0
      for(let k=head[v];k!==-1;k=link[k]) {
        const b=3*i[next(k)],f=k-k%3
        const u=p[b]-p[a],w=p[b+1]-p[a+1],t=p[b+2]-p[a+2]
        x+=u;y+=w;z+=t;N++
        X+=normal[f];Y+=normal[f+1];Z+=normal[f+2]
        length+=Math.sqrt(u*u+w*w+t*t)
      }
      // A protruding cone has neighbours on the same side of its
      // tangent plane. A deeply hollowed pocket has the opposite sign.
      const cone=-(x*X+y*Y+z*Z)/(length*Math.sqrt(X*X+Y*Y+Z*Z)+1e-20)
      const amount=Math.max(pressure[v],(cone-.408)*1.76)
      if(amount<.04)continue
      const distance=Math.sqrt(x*x+y*y+z*z)
      const reach=cone>.58?1.64:1.04
      let s=Math.min(amount/N,(cell*reach-travel[v])/(distance+1e-20))
      while(s*N>.015&&!safe(v,s*x,s*y,s*z))s*=.5
      if(s*N<=.015)continue
      p[a]+=s*x;p[a+1]+=s*y;p[a+2]+=s*z
      travel[v]+=distance*s
      changed=true
    }
    if(!changed)break
  }
}
