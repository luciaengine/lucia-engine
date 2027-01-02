import {leafFinish} from './lamina.js'
import {slots,leafSlots,variantCount,cross,unit} from './shoots.js'
import {bladeShape,twigShape} from './blades.js'

// Pictures of every shoot variant from all sides. Beyond a few metres a shoot
// is one quad that shows the picture nearest to its view, so it keeps the
// leaves, gaps and thickness of the shoot from any direction.
// Two charts, both weighted by coverage so that they can be averaged:
//   0  normal of the upper leaf face, random number of the leaf
//   1  share of twig, depth towards the viewer, coverage of the bare twigs
//      without any leaves before them, coverage
export const viewCount=20,columns=16,tile=160,gutter=6

// Evenly spread directions, in the frame of the shoot.
export const views=Array.from({length:viewCount},(_,i)=>{
  const z=1-(2*i+1)/viewCount,a=i*2.399963,s=Math.sqrt(1-z*z)
  return [s*Math.cos(a),s*Math.sin(a),z]
})
export function viewBasis(v){
  const x=unit(cross(Math.abs(v[2])<.95?[0,0,1]:[0,1,0],v))
  return [x,cross(v,x)]
}
const turn=(d,o,x,y,z)=>{
  const X=d[o],Y=d[o+1],Z=d[o+2],W=d[o+3],a=Y*z-Z*y+W*x,b=Z*x-X*z+W*y,c=X*y-Y*x+W*z
  return [x+2*(Y*c-Z*b),y+2*(Z*a-X*c),z+2*(X*b-Y*a)]
}

/** Corners of every element of a variant in shoot space, with its normals. */
export function shootMesh({data},leaf,variant){
  const blade=bladeShape(leaf.outline,2,leaf.cordate),position=[],normal=[],meta=[],index=[]
  for(let i=0;i<slots;i++){
    const e=12*(variant*slots+i),stem=i>=leafSlots,s=stem?twigShape:blade,L=data[e+8],W=data[e+9],curl=stem?0:data[e+10],at=position.length/3
    if(!L)continue
    for(let j=0;j<s.p.length;j+=3){
      const x=s.p[j],y=s.p[j+1],z=s.p[j+2]
      const p=turn(data,e+4,x*W/2,y*L,z*W*.18-y*y*L*.32*curl)
      position.push(p[0]+data[e],p[1]+data[e+1],p[2]+data[e+2])
      normal.push(...unit(turn(data,e+4,-leafFinish.slope*x,.64*y*curl,1)));meta.push(data[e+11],stem?1:0)
    }
    for(const k of s.index)index.push(k+at)
  }
  return {position,normal,meta,index}
}

// Fit a parallelogram to a projected spray. Each candidate is a pair of
// parallel support lines. Two pairs bound every vertex, including bare twigs.
// Avoid very acute corners so a mip texel still covers a compact patch.
const axes=Array.from({length:16},(_,i)=>[Math.cos(i*Math.PI/16),Math.sin(i*Math.PI/16)])
function crop(q,frames,skew,at,rim,n){
  const spans=axes.map(([x,y])=>{
    let lo=Infinity,hi=-Infinity
    for(let i=0;i<q.length;i+=3){
      const t=x*q[i]+y*q[i+1]
      lo=Math.min(lo,t);hi=Math.max(hi,t)
    }
    return {x,y,c:(lo+hi)*.5,r:(hi-lo)*.5/rim}
  })
  let best=Infinity,a,b,d
  for(let i=0;i<spans.length;i++)for(let j=i+1;j<spans.length;j++){
    const u=spans[i],v=spans[j],det=u.x*v.y-u.y*v.x
    if(det<.8)continue
    const area=u.r*v.r/det
    if(area<best){best=area;a=u;b=v;d=det}
  }
  frames.set([a.c,b.c,a.r,b.r],at)
  // Two columns of the inverse, shared by live cards and whole-tree bakes.
  skew.set([b.y/d,-b.x/d,-a.y/d,a.x/d],at)
  for(let i=0;i<q.length;i+=3){
    const x=q[i],y=q[i+1]
    q[i]=((x*a.x+y*a.y-a.c)/a.r*.5+.5)*n
    q[i+1]=((x*b.x+y*b.y-b.c)/b.r*.5+.5)*n
  }
}

// Leave the full gutters in the texture for filtering but submit only two
// pixels of empty border on each side of the quad.
export const cardEdge=size=>Math.max(.8,1-2*(gutter-2)/size)

/**
 * rows picks some rows of the sheet, so that several workers can share the work.
 * joinPictures puts such parts together again, first row first.
 */
export const pictureRows=Math.ceil(variantCount*viewCount/columns)
export function joinPictures(parts){
  const {width,reach}=parts[0],height=parts.reduce((s,p)=>s+p.height,0),out={width,height,normal:new Uint8Array(width*height*4),cover:new Uint8Array(width*height*4),frames:new Float32Array(parts[0].frames.length),skew:new Float32Array(parts[0].frames.length),reach}
  let at=0
  for(const p of parts){
    out.normal.set(p.normal,at);out.cover.set(p.cover,at);at+=p.normal.length
    for(let i=0;i<p.frames.length;i+=4)if(p.frames[i+2]){
      out.frames.set(p.frames.subarray(i,i+4),i)
      out.skew.set(p.skew?.subarray(i,i+4)??[1,0,0,1],i)
    }
  }
  return out
}
export function shootPictures(shoots,leaf,{size=tile,fine=2,rows=[0,pictureRows]}={}){
  const meshes=Array.from({length:variantCount},(_,v)=>shootMesh(shoots,leaf,v))
  // Every picture is cropped to its shoot: middle and half size in the plane
  // of the view. The depth is stored over a common range.
  let reach=0
  for(const m of meshes)for(let i=0;i<m.position.length;i+=3)reach=Math.max(reach,Math.hypot(m.position[i],m.position[i+1],m.position[i+2]))
  const frames=new Float32Array(variantCount*viewCount*4),skew=new Float32Array(frames.length),rim=1-2*gutter/size
  const width=columns*size,height=(rows[1]-rows[0])*size
  const a=new Uint8Array(width*height*4),b=new Uint8Array(width*height*4),n=size*fine,depth=new Float32Array(n*n),own=new Int32Array(n*n),bare=new Uint8Array(n*n)
  for(let i=0;i<a.length;i+=4)a[i]=a[i+1]=a[i+2]=128
  const sums=new Float32Array(8),normals=new Float32Array(3*n*n)
  meshes.forEach((m,variant)=>views.forEach((v,k)=>{
    const at=variant*viewCount+k,row=Math.floor(at/columns)
    if(row<rows[0]||row>=rows[1])return
    const [r,u]=viewBasis(v),count=m.position.length/3,q=new Float32Array(count*3)
    for(let i=0;i<count;i++){
      const x=m.position[3*i],y=m.position[3*i+1],z=m.position[3*i+2]
      q[3*i]=x*r[0]+y*r[1]+z*r[2];q[3*i+1]=x*u[0]+y*u[1]+z*u[2]
      q[3*i+2]=(x*v[0]+y*v[1]+z*v[2])/reach
    }
    crop(q,frames,skew,4*at,rim,n)
    depth.fill(-9);own.fill(-1);bare.fill(0)
    for(let i=0;i<m.index.length;i+=3){
      const [A,B,C]=[m.index[i]*3,m.index[i+1]*3,m.index[i+2]*3],ax=q[A],ay=q[A+1],bx=q[B],by=q[B+1],cx=q[C],cy=q[C+1]
      const stem=m.meta[2*m.index[i]+1]
      const d=(bx-ax)*(cy-ay)-(by-ay)*(cx-ax)
      if(!d)continue
      const x0=Math.max(0,Math.ceil(Math.min(ax,bx,cx)-.5)),x1=Math.min(n-1,Math.floor(Math.max(ax,bx,cx)-.5))
      const y0=Math.max(0,Math.ceil(Math.min(ay,by,cy)-.5)),y1=Math.min(n-1,Math.floor(Math.max(ay,by,cy)-.5))
      for(let y=y0;y<=y1;y++)for(let x=x0;x<=x1;x++){
        const X=x+.5,Y=y+.5,s=((X-ax)*(cy-ay)-(Y-ay)*(cx-ax))/d,t=((bx-ax)*(Y-ay)-(by-ay)*(X-ax))/d
        if(s<0||t<0||s+t>1)continue
        const z=q[A+2]*(1-s-t)+q[B+2]*s+q[C+2]*t,j=y*n+x
        if(stem)bare[j]=1
        if(z>depth[j]){
          depth[j]=z;own[j]=m.index[i]
          // Using just vertex A turns a whole facet into one mirror.
          for(let k=0;k<3;k++)normals[3*j+k]=m.normal[A+k]*(1-s-t)+m.normal[B+k]*s+m.normal[C+k]*t
        }
      }
    }
    const ox=at%columns*size,oy=(row-rows[0])*size
    for(let y=0;y<size;y++)for(let x=0;x<size;x++){
      sums.fill(0)
      for(let f=0;f<fine*fine;f++){
        const j=(y*fine+Math.floor(f/fine))*n+x*fine+f%fine,o=own[j]
        sums[6]+=bare[j]
        if(o<0)continue
        for(let c=0;c<3;c++)sums[c]+=normals[3*j+c]
        sums[3]+=m.meta[2*o];sums[4]+=m.meta[2*o+1];sums[5]+=depth[j]*.5+.5;sums[7]++
      }
      if(!sums[7])continue
      const i=4*((oy+y)*width+ox+x),w=255/(fine*fine)
      for(let c=0;c<3;c++)a[i+c]=Math.round(127.5+.5*sums[c]*w)
      a[i+3]=Math.round(sums[3]*w);b[i]=Math.round(sums[4]*w);b[i+1]=Math.round(sums[5]*w);b[i+2]=Math.round(sums[6]*w);b[i+3]=Math.round(sums[7]*w)
    }
  }))
  return {width,height,normal:a,cover:b,frames,skew,reach}
}
