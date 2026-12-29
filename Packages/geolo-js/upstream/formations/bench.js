import {Shell,lerp} from './shell.js'

// A low rock bench is one solid. Both the top and the undercut return
// share the perimeter. Every tier contains the same coarse grid, and the
// extra samples cannot overtake the nominated summit.
export function bench({level,size:[,height],root},width,depth,sample,returnAt) {
  const mesh=new Shell(),stride=4>>level,nx=width*stride,nz=depth*stride
  mesh.body(()=>{
    const grid=[]
    let peak=-Infinity
    for(let j=0;j<=nz;j++){
      const row=[]
      for(let i=0;i<=nx;i++){
        const [x,y,z,tint]=sample(2*i/nx-1,2*j/nz-1)
        if(i%stride===0&&j%stride===0)peak=Math.max(peak,y)
        row.push(mesh.vertex([x,y,z],tint))
      }
      grid.push(row)
    }
    for(let j=0;j<=nz;j++)for(let i=0;i<=nx;i++){
      const k=3*grid[j][i]+1
      const ceiling=(i%stride||j%stride)?.9995:1
      mesh.positions[k]=mesh.source[k]=height*Math.min(ceiling,mesh.positions[k]/peak)
    }
    const up=(a,b,c)=>{
      const p=mesh.positions
      return (p[3*b+2]-p[3*a+2])*(p[3*c]-p[3*a])-(p[3*b]-p[3*a])*(p[3*c+2]-p[3*a+2])
    }
    for(let j=0;j<nz;j++)for(let i=0;i<nx;i++){
      const a=grid[j][i],b=grid[j][i+1],c=grid[j+1][i],d=grid[j+1][i+1]
      // A pluck across a low-detail corner can make a quad concave.
      // Choose the shorter of the diagonals lying inside the outline.
      const diagonal=up(a,c,d)>0&&up(a,d,b)>0
      if(!diagonal||up(a,c,b)>0&&up(b,c,d)>0&&mesh.span(b,c)<mesh.span(a,d)){
        mesh.face(a,c,b);mesh.face(b,c,d)
      }
      else {mesh.face(a,c,d);mesh.face(a,d,b)}
    }
    const rim=[...grid[0],...grid.slice(1).map(row=>row[nx]),
      ...grid[nz].slice(0,nx).reverse(),...grid.slice(1,nz).reverse().map(row=>row[0])]
    let prev=rim
    for(const t of level===0?[.11,.34,.66,1]:level===1?[.34,.66,1]:[.34,1]){
      const next=rim.map(k=>{
        const x=mesh.positions[3*k],z=mesh.positions[3*k+2]
        const y=lerp(mesh.positions[3*k+1],-root,t)
        const [scale,tint]=returnAt(x,y,z,t)
        return mesh.vertex([x*scale,y,z*scale],tint)
      })
      for(let k=0;k<rim.length;k++){
        const l=(k+1)%rim.length
        mesh.face(prev[k],prev[l],next[k]);mesh.face(next[k],prev[l],next[l])
      }
      prev=next
    }
    const centre=mesh.vertex([0,-root,0],[.71,.72,.74])
    for(let k=0;k<prev.length;k++)mesh.face(centre,prev[k],prev[(k+1)%prev.length])
  })
  return mesh
}
