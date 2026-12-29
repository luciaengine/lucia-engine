import {sediment} from './geology.js'

// A slab follows the original deposit. Its rear joint and the two lateral
// fractures lean independently of the bedding. Positive distances stay
// in the wall and negative distances are the part to be released.
export function breakField({source,size},noise) {
  if(![source,size].every(p=>Array.isArray(p)&&p.length===3&&p.every(Number.isFinite))||!size.every(d=>d>0))
    throw new RangeError('A fracture needs a finite source and positive XYZ size')
  const [a,b,c]=source,[w,h,d]=size.map(v=>.5*v),level=sediment(a,b,c)
  return (x,y,z)=>{
    const u=x-a,v=y-b,t=z-c
    if(Math.abs(u)>w+.54||Math.abs(t)>d+.5||Math.abs(v)>h+.5)return 1
    const n=noise.fbm3(x*3.1,y*3.7,z*3.4,2)
    const s=sediment(x,y,z)-level
    const edge=Math.abs(u+.19*t-.16*v+.055*n)-w
    const bedding=Math.abs(s+.024*n+.018*Math.sin(u*5+t))-(h-.038*u+.016*n)
    const joint=Math.abs(t-.116*u+.26*v+.079*n)-d
    return Math.max(edge,bedding,joint,edge+joint+.19,edge+bedding+.043)
  }
}

// A tetrahedron may meet air, the retained wall and a loose fragment.
// Assemble each internal face only once, then emit the same indices with
// opposite winding. On a three-material face the meeting point lies on
// the existing exterior contour, shared by the two incident tetrahedra.
export function fracturePartition(field) {
  const loose=[],junctions=new Map()
  function split(tet,corners,values,edge,p,wall,nx,ny) {
    const groups=[[],[],[]]
    for(const k of tet) {
      const i=corners[k]
      groups[values[i]>=0?0:field[i]<0?2:1].push(i)
    }
    const [air,solid,fall]=groups
    if(!fall.length)return false
    if(fall.length===4)return true
    const outputs=[null,wall,loose]
    function emit(a,b,start,end,vertices) {
      // The first vertex is on the oriented lattice edge start -> end.
      const dx=end%nx-start%nx,dy=Math.floor(end/nx)%ny-Math.floor(start/nx)%ny
      const dz=Math.floor(end/(nx*ny))-Math.floor(start/(nx*ny))
      const A=vertices[0],B=vertices[1],C=vertices[2]
      const x=p[3*B]-p[3*A],y=p[3*B+1]-p[3*A+1],z=p[3*B+2]-p[3*A+2]
      const u=p[3*C]-p[3*A],v=p[3*C+1]-p[3*A+1],w=p[3*C+2]-p[3*A+2]
      if((y*w-z*v)*dx+(z*u-x*w)*dy+(x*v-y*u)*dz<0)[a,b]=[b,a]
      for(let j=2;j<vertices.length;j++){
        outputs[a]?.push(A,vertices[j-1],vertices[j])
        outputs[b]?.push(A,vertices[j],vertices[j-1])
      }
    }
    if(!air.length||!solid.length) {
      const neighbor=air.length?0:1,rest=groups[neighbor]
      const [u,v]=fall,[m,n]=rest
      const ring=fall.length===2?[edge(u,m),edge(u,n),edge(v,n),edge(v,m)]:
        fall.length===1?rest.map(i=>edge(u,i)):fall.map(i=>edge(i,m))
      emit(2,neighbor,u,m,ring)
      return true
    }
    function junction(i,j,k) {
      const [m,n,o]=values[i]>=0?[i,j,k]:values[j]>=0?[j,i,k]:[k,i,j]
      const a=edge(m,n),b=edge(m,o),key=Math.min(a,b)*67108864+Math.max(a,b)
      if(junctions.has(key))return junctions.get(key)
      const id=p.length/3
      for(let axis=0;axis<3;axis++)p.push((p[3*a+axis]+p[3*b+axis])*.5)
      junctions.set(key,id)
      return id
    }
    const a=groups.findIndex(q=>q.length===2),b=(a+1)%3,c=(a+2)%3
    const [u,v]=groups[a],m=groups[b][0],n=groups[c][0]
    const first=junction(u,m,n),second=junction(v,m,n)
    emit(a,b,u,m,[edge(u,m),edge(v,m),second,first])
    emit(a,c,u,n,[edge(u,n),edge(v,n),second,first])
    emit(b,c,m,n,[edge(m,n),first,second])
    return true
  }
  return {field,loose,split}
}
