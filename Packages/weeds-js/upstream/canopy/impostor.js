import {packetCount} from './tree.js'
import {views,viewBasis,viewCount,columns,tile as pictureTile} from './pictures.js'
import {variantCount} from './shoots.js'

// Pictures of a whole tree from the upper half of all directions, for trees
// further away than a texel is wide. Drawn on the CPU from the pictures of the
// shoots and the wood, so a worker can do it. The charts hold what the light
// needs, not a finished colour: the same light volume shades them.
//   0  normal, random number of the leaf    1  wood, depth, new growth, coverage
// Both are weighted by coverage.
export const grid=7,farTile=128,farSize=grid*farTile

// Directions over a square: the middle looks straight down, the rim is level.
export function farView(i,j){
  const u=2*i/(grid-1)-1,v=2*j/(grid-1)-1,x=(u+v)/2,z=(u-v)/2,y=1-Math.abs(x)-Math.abs(z),l=Math.hypot(x,y,z)
  return [x/l,y/l,z/l]
}
export function farBasis([x,y,z]){
  const l=Math.hypot(x,z)
  const r=l<1e-4?[1,0,0]:[z/l,0,-x/l]
  return [r,[y*r[2]-z*r[1],z*r[0]-x*r[2],x*r[1]-y*r[0]]]
}
const turn=(a,b,c,w,x,y,z)=>{
  const X=b*z-c*y+w*x,Y=c*x-a*z+w*y,Z=a*y-b*x+w*z
  return [x+2*(b*Z-c*Y),y+2*(c*X-a*Z),z+2*(a*Y-b*X)]
}

// Shoots are about ten pixels wide here. Every fourth texel of their pictures
// is enough, and both charts side by side stay in the cache.
const small=40,thin=pictureTile/small,sheets=new WeakMap()
/** What a worker needs of the shoot pictures to draw whole trees. */
export function smallSheet(p){
  if(p.small)return p
  if(!sheets.has(p)){
    const w=p.width/thin,h=p.height/thin,data=new Uint8Array(w*h*8)
    for(let y=0;y<h;y++)for(let x=0;x<w;x++){
      const from=4*((y*thin+(thin>>1))*p.width+x*thin+(thin>>1)),to=8*(y*w+x)
      for(let k=0;k<4;k++){data[to+k]=p.cover[from+k];data[to+4+k]=p.normal[from+k]}
    }
    sheets.set(p,{small:true,data,width:w,frames:p.frames,skew:p.skew,reach:p.reach})
  }
  return sheets.get(p)
}

export function pictureBounds({packets:P,count,volume,height}){
  const centre=[volume.low[0]+volume.size/2,height*.5,volume.low[2]+volume.size/2]
  let radius=height*.52
  for(let i=0;i<count;i++)radius=Math.max(radius,Math.hypot(P[12*i]-centre[0],P[12*i+1]-centre[1],P[12*i+2]-centre[2])+.5*P[12*i+3])
  return {centre,radius}
}

// rows: draw only these rows of the seven, for several workers at once.
export function treePictures(tree,shootSheet,{fine=2,rows=[0,grid],woodOnly=false}={}){
  // The winter silhouette must use the same registration as the leaves.
  const {packets:P}=tree,count=woodOnly?0:tree.count,wood=tree.wood[2],{centre,radius}=pictureBounds(tree)
  const pictures=smallSheet(shootSheet),{data:T,width:across}=pictures
  const axes=Array.from({length:viewCount*variantCount},(_,i)=>{
    const [x,y]=basis[i%viewCount],s=pictures.skew
    if(!s)return [x,y]
    const axis=j=>x.map((a,k)=>a*s[j]+y[k]*s[j+1])
    return [axis(i*4),axis(i*4+2)]
  })
  const n=farTile*fine,k=n/2/radius,depth=new Float32Array(n*n),hit=new Float32Array(n*n*7)
  const blocks=n>>3,closed=new Float32Array(blocks*blocks),order=new Uint32Array(count),shelf=new Uint8Array(count),starts=new Uint32Array(257)
  const size=farSize*farTile*(rows[1]-rows[0])*4,a=new Uint8Array(size),b=new Uint8Array(size)
  for(let i=0;i<a.length;i+=4)a[i]=a[i+1]=a[i+2]=128
  for(let gj=rows[0];gj<rows[1];gj++)for(let gi=0;gi<grid;gi++){
    const D=farView(gi,gj),[R,U]=farBasis(D)
    depth.fill(-1e9);closed.fill(-1e9)
    const put=(x,y,d,X,Y,Z,h,stem,young)=>{
      const j=y*n+x
      if(d<=depth[j])return
      depth[j]=d
      const o=7*j;hit[o]=X;hit[o+1]=Y;hit[o+2]=Z;hit[o+3]=h;hit[o+4]=stem;hit[o+5]=young;hit[o+6]=1
    }
    const flat=(x,y,z)=>[((x-centre[0])*R[0]+(z-centre[2])*R[2])*k+n/2,((x-centre[0])*U[0]+(y-centre[1])*U[1]+(z-centre[2])*U[2])*k+n/2,(x-centre[0])*D[0]+(y-centre[1])*D[1]+(z-centre[2])*D[2]]
    // Nearest shoots first, in 256 shelves: most of what follows is hidden and
    // drops out before its picture is looked up.
    starts.fill(0)
    for(let i=0;i<count;i++){
      const d=(P[12*i]-centre[0])*D[0]+(P[12*i+1]-centre[1])*D[1]+(P[12*i+2]-centre[2])*D[2]
      starts[(shelf[i]=Math.max(0,Math.min(255,Math.floor((1-d/radius)*128))))+1]++
    }
    for(let i=0;i<256;i++)starts[i+1]+=starts[i]
    for(let i=0;i<count;i++)order[starts[shelf[i]]++]=i
    for(let e=0;e<count;e++){
      // Now and then note how far back each block of pixels is closed.
      if(e%1024===0&&e)for(let v=0;v<blocks;v++)for(let u=0;u<blocks;u++){
        let low=1e9
        for(let y=v*8;y<v*8+8;y++)for(let x=u*8;x<u*8+8;x++)if(depth[y*n+x]<low)low=depth[y*n+x]
        closed[v*blocks+u]=low
      }
      const i=order[e],o=12*i,s=P[o+3],qa=P[o+4],qb=P[o+5],qc=P[o+6],qw=P[o+7]
      const L=turn(-qa,-qb,-qc,qw,D[0],D[1],D[2])
      let which=0,best=-2
      for(let v=0;v<viewCount;v++){const f=L[0]*views[v][0]+L[1]*views[v][1]+L[2]*views[v][2];if(f>best){best=f;which=v}}
      const number=P[o+8]*viewCount+which|0,[vx,vy]=axes[number],f=4*number
      const cx=pictures.frames[f],cy=pictures.frames[f+1],w=pictures.frames[f+2],h=pictures.frames[f+3]
      const at=turn(qa,qb,qc,qw,vx[0]*cx+vy[0]*cy,vx[1]*cx+vy[1]*cy,vx[2]*cx+vy[2]*cy)
      const X=turn(qa,qb,qc,qw,vx[0]*w*s,vx[1]*w*s,vx[2]*w*s),Y=turn(qa,qb,qc,qw,vy[0]*h*s,vy[1]*h*s,vy[2]*h*s)
      const m=flat(P[o]+at[0]*s,P[o+1]+at[1]*s,P[o+2]+at[2]*s)
      const ax=(X[0]*R[0]+X[2]*R[2])*k,ay=(X[0]*U[0]+X[1]*U[1]+X[2]*U[2])*k,az=X[0]*D[0]+X[1]*D[1]+X[2]*D[2]
      const bx=(Y[0]*R[0]+Y[2]*R[2])*k,by=(Y[0]*U[0]+Y[1]*U[1]+Y[2]*U[2])*k,bz=Y[0]*D[0]+Y[1]*D[1]+Y[2]*D[2],det=ax*by-ay*bx
      if(Math.abs(det)<1e-6)continue
      const ex=Math.abs(ax)+Math.abs(bx),ey=Math.abs(ay)+Math.abs(by),x1=Math.min(n-1,Math.floor(m[0]+ex)),y1=Math.min(n-1,Math.floor(m[1]+ey))
      const over=pictures.reach*s,front=m[2]+Math.abs(az)+Math.abs(bz)+over,x0=Math.max(0,Math.ceil(m[0]-ex-.5)),y0=Math.max(0,Math.ceil(m[1]-ey-.5))
      let hidden=true
      for(let v=y0>>3;hidden&&v<=y1>>3;v++)for(let u=x0>>3;u<=x1>>3;u++)if(closed[v*blocks+u]<front){hidden=false;break}
      if(hidden)continue
      const ox=number%columns*small,oy=(number/columns|0)*small
      for(let y=y0;y<=y1;y++)for(let x=x0;x<=x1;x++){
        const dx=x+.5-m[0],dy=y+.5-m[1],p=(dx*by-dy*bx)/det,q=(ax*dy-ay*dx)/det
        if(p<=-1||p>=1||q<=-1||q>=1)continue
        const base=m[2]+p*az+q*bz,behind=depth[y*n+x]
        if(base+over<=behind)continue
        const t=8*((oy+((q*.5+.5)*small|0))*across+ox+((p*.5+.5)*small|0)),c=T[t+3]
        // Keep a majority of the shoot's four coverage samples. Counting
        // every half-covered texel as solid swells the distant silhouette.
        if(c<=128)continue
        const d=base+(T[t+1]/c*2-1)*pictures.reach*s
        if(d<=behind)continue
        const l=255/c/127.5,N=turn(qa,qb,qc,qw,(T[t+4]-127.5)*l,(T[t+5]-127.5)*l,(T[t+6]-127.5)*l)
        put(x,y,d,N[0],N[1],N[2],Math.min(1,T[t+7]/c),Math.min(1,T[t]/c),Math.max(0,P[o+11]))
      }
    }
    const {position:V,normal:N,index}=wood
    for(let i=0;i<index.length;i+=3){
      const A=3*index[i],B=3*index[i+1],C=3*index[i+2]
      if(N[A]*D[0]+N[A+1]*D[1]+N[A+2]*D[2]<-.4)continue
      const p=flat(V[A],V[A+1],V[A+2]),q=flat(V[B],V[B+1],V[B+2]),r=flat(V[C],V[C+1],V[C+2])
      const det=(q[0]-p[0])*(r[1]-p[1])-(q[1]-p[1])*(r[0]-p[0])
      if(Math.abs(det)<1e-9)continue
      const x1=Math.min(n-1,Math.floor(Math.max(p[0],q[0],r[0])-.5)),y1=Math.min(n-1,Math.floor(Math.max(p[1],q[1],r[1])-.5))
      for(let y=Math.max(0,Math.ceil(Math.min(p[1],q[1],r[1])-.5));y<=y1;y++)for(let x=Math.max(0,Math.ceil(Math.min(p[0],q[0],r[0])-.5));x<=x1;x++){
        const X=x+.5-p[0],Y=y+.5-p[1],s=(X*(r[1]-p[1])-Y*(r[0]-p[0]))/det,t=((q[0]-p[0])*Y-(q[1]-p[1])*X)/det
        if(s<0||t<0||s+t>1)continue
        put(x,y,p[2]+(q[2]-p[2])*s+(r[2]-p[2])*t,N[A],N[A+1],N[A+2],.5,1,0)
      }
    }
    const w=255/(fine*fine)
    for(let y=0;y<farTile;y++)for(let x=0;x<farTile;x++){
      let X=0,Y=0,Z=0,h=0,stem=0,young=0,far=0,c=0
      for(let e=0;e<fine*fine;e++){
        const j=(y*fine+Math.floor(e/fine))*n+x*fine+e%fine
        if(depth[j]<-1e8)continue
        const o=7*j;X+=hit[o];Y+=hit[o+1];Z+=hit[o+2];h+=hit[o+3];stem+=hit[o+4];young+=hit[o+5];far+=Math.max(0,Math.min(1,depth[j]/radius*.5+.5));c++
      }
      if(!c)continue
      const i=4*(((gj-rows[0])*farTile+y)*farSize+gi*farTile+x)
      a[i]=127.5+.5*w*X;a[i+1]=127.5+.5*w*Y;a[i+2]=127.5+.5*w*Z;a[i+3]=w*h
      b[i]=w*stem;b[i+1]=w*far;b[i+2]=w*young;b[i+3]=w*c
    }
  }
  return {normal:a,cover:b,centre,radius}
}
const basis=views.map(viewBasis)
